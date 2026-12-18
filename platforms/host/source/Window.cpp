// The windowed simulator: the screen, a pad grid with the pads' LEDs, the keyboard as the
// front panel, and the firmware's audio on the computer's output.
//
// Threads mirror the device: this (main) thread runs the main loop and handles input, the way
// the IMX main loop polls the I2C keypad; SDL's audio thread is the audio DMA interrupt and
// renders each 128-frame block under hostRuntime's interrupt lock.
#include "Ft812Model.h"
#include "Ft812Renderer.h"
#include "HostAudio.h"
#include "HostPlatform.h"
#include "HostRuntime.h"
#include "Script.h"
#include "Tracker.h"

#include <SDL.h>

#include <chrono>
#include <cstdio>
#include <ctime>
#include <thread>
#include <vector>

uint8_t isAudioOutMuted(); // HostPlatform.cpp

namespace
{
constexpr int kScreenW = Ft812Model::kWidth;
constexpr int kScreenH = Ft812Model::kHeight;
constexpr int kMargin = 16;
#ifdef TRACKER_MINI
constexpr int kPadRows = 0;
#else
constexpr int kPadRows = 4;
#endif
constexpr int kPadCols = 12;
constexpr int kPadGap = 6;
constexpr int kPadW = (kScreenW - (kPadCols - 1) * kPadGap) / kPadCols;
constexpr int kPadH = 38;
constexpr int kPadsTop = kMargin + kScreenH + kMargin;
constexpr int kWindowW = kScreenW + 2 * kMargin;
constexpr int kWindowH = kPadsTop + (kPadRows > 0 ? kPadRows * (kPadH + kPadGap) - kPadGap + kMargin : 0);

// Keys by position (scancodes), so the layout is the same on any keyboard language.
struct KeyBinding
{
    SDL_Scancode key;
    int button;
};
constexpr KeyBinding kKeys[] = {
    // The eight buttons under the screen
    { SDL_SCANCODE_1, 0 },
    { SDL_SCANCODE_2, 1 },
    { SDL_SCANCODE_3, 2 },
    { SDL_SCANCODE_4, 3 },
    { SDL_SCANCODE_5, 4 },
    { SDL_SCANCODE_6, 5 },
    { SDL_SCANCODE_7, 6 },
    { SDL_SCANCODE_8, 7 },
    // Function keys, three rows of five
    { SDL_SCANCODE_Q, 8 },  // params
    { SDL_SCANCODE_W, 9 },  // perform
    { SDL_SCANCODE_E, 10 }, // file
    { SDL_SCANCODE_R, 11 }, // config
    { SDL_SCANCODE_T, 12 }, // master
    { SDL_SCANCODE_A, 13 }, // sample load
    { SDL_SCANCODE_S, 14 }, // sample play
    { SDL_SCANCODE_D, 15 }, // sample edit
    { SDL_SCANCODE_F, 16 }, // sample rec
    { SDL_SCANCODE_G, 17 }, // song
    { SDL_SCANCODE_Z, 18 }, // note
    { SDL_SCANCODE_X, 19 }, // instr
    { SDL_SCANCODE_C, 20 }, // fx2 / vol
    { SDL_SCANCODE_V, 21 }, // fx1 / fx
    { SDL_SCANCODE_B, 22 }, // pattern
    // Transport and editing
    { SDL_SCANCODE_SPACE, 23 },     // play
    { SDL_SCANCODE_TAB, 24 },       // copy
    { SDL_SCANCODE_INSERT, 25 },    // insert
    { SDL_SCANCODE_BACKSLASH, 25 }, // insert, for keyboards without the key
    { SDL_SCANCODE_UP, 26 },
    { SDL_SCANCODE_BACKSPACE, 27 }, // delete
    { SDL_SCANCODE_DELETE, 27 },
    { SDL_SCANCODE_RETURN, 28 }, // rec
    { SDL_SCANCODE_LSHIFT, 29 },
    { SDL_SCANCODE_RSHIFT, 29 },
    { SDL_SCANCODE_LEFT, 30 },
    { SDL_SCANCODE_DOWN, 31 },
    { SDL_SCANCODE_RIGHT, 32 },
    // Tracker Mini's own buttons
    { SDL_SCANCODE_H, 33 }, // middle
    { SDL_SCANCODE_Y, 34 }, // menu
    { SDL_SCANCODE_U, 35 }, // fn1
    { SDL_SCANCODE_I, 36 }, // fn2
    { SDL_SCANCODE_O, 37 }, // fn3
    { SDL_SCANCODE_P, 38 }, // fn4
    { SDL_SCANCODE_SEMICOLON, 39 }, // +10
    { SDL_SCANCODE_L, 40 },         // +1
    { SDL_SCANCODE_K, 41 },         // -1
    { SDL_SCANCODE_J, 42 },         // -10
    { SDL_SCANCODE_GRAVE, 43 },     // game
};

int buttonFor(SDL_Scancode key)
{
    for (const KeyBinding& k : kKeys)
        if (k.key == key)
            return k.button;
    return -1;
}

int padAt(int x, int y)
{
    if (kPadRows == 0 || y < kPadsTop || x < kMargin)
        return -1;
    const int col = (x - kMargin) / (kPadW + kPadGap);
    const int row = (y - kPadsTop) / (kPadH + kPadGap);
    const int inX = (x - kMargin) % (kPadW + kPadGap), inY = (y - kPadsTop) % (kPadH + kPadGap);
    if (col >= kPadCols || row >= kPadRows || inX >= kPadW || inY >= kPadH)
        return -1;
    return row * kPadCols + col;
}

// -- audio ----------------------------------------------------------------------------------------
int16_t gPending[hostRuntime::kBlockSamples * 2];
int gPendingFrames = 0;

void audioCallback(void*, Uint8* stream, int bytes)
{
    int16_t* out = reinterpret_cast<int16_t*>(stream);
    int frames = bytes / 4;
    while (frames > 0)
    {
        if (gPendingFrames == 0)
        {
            hostRuntime::runAudioBlockFromThread();
            memcpy(gPending, hostAudio::lastBlock(), sizeof(gPending));
            gPendingFrames = hostRuntime::kBlockSamples;
        }
        const int offset = hostRuntime::kBlockSamples - gPendingFrames;
        const int n = std::min(frames, gPendingFrames);
        // The codec's headphone volume and the startup mute happen after the DAC on the device.
        const float gain = isAudioOutMuted() ? 0.0f : hostPlatform().codec().volume();
        for (int i = 0; i < 2 * n; i++)
            out[i] = (int16_t)(gPending[2 * offset + i] * gain);
        out += 2 * n;
        frames -= n;
        gPendingFrames -= n;
    }
}

std::string timestampedName()
{
    char name[64];
    const std::time_t t = std::time(nullptr);
    std::strftime(name, sizeof(name), "tracker-sim-%Y%m%d-%H%M%S.png", std::localtime(&t));
    return name;
}
} // namespace

// `seconds` > 0 closes the window after that long (for smoke tests); 0 runs until closed.
int runWindow(Tracker* tracker, double seconds, Script* script)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0)
    {
        fprintf(stderr, "tracker-sim: SDL couldn't start: %s\n", SDL_GetError());
        return 1;
    }
#ifdef TRACKER_MINI
    const char* title = "Tracker Mini simulator";
#else
    const char* title = "Tracker+ simulator";
#endif
    SDL_Window* window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, kWindowW,
                                          kWindowH, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer* renderer =
      window ? SDL_CreateRenderer(window, -1, 0) : nullptr;
    if (renderer == nullptr)
    {
        fprintf(stderr, "tracker-sim: no window: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_RenderSetLogicalSize(renderer, kWindowW, kWindowH);
    SDL_Texture* screen =
      SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, kScreenW, kScreenH);

    SDL_AudioSpec want{}, have{};
    want.freq = (int)hostRuntime::kSampleRate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 256;
    want.callback = audioCallback;
    SDL_AudioDeviceID audio = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (audio == 0)
        fprintf(stderr, "tracker-sim: no audio output (%s); running silent\n", SDL_GetError());
    else
        SDL_PauseAudioDevice(audio, 0);

    std::vector<uint8_t> rgb;
    uint32_t shownSwaps = ~0u;
    int heldPad = -1;
    bool running = true;
    auto lastPresent = std::chrono::steady_clock::now();
    const auto started = lastPresent;

    while (running)
    {
        SDL_Event e;
        while (SDL_PollEvent(&e))
        {
            switch (e.type)
            {
                case SDL_QUIT: running = false; break;
                case SDL_KEYDOWN:
                case SDL_KEYUP:
                {
                    const SDL_Scancode key = e.key.keysym.scancode;
                    const bool down = e.type == SDL_KEYDOWN;
                    if (down && (key == SDL_SCANCODE_LEFTBRACKET || key == SDL_SCANCODE_RIGHTBRACKET))
                    {
                        // The encoder; key repeat turns it continuously.
                        hostPlatform().turnEncoder(key == SDL_SCANCODE_LEFTBRACKET ? -1 : 1);
                        break;
                    }
                    if (down && key == SDL_SCANCODE_F12 && !e.key.repeat)
                    {
                        const std::string name = timestampedName();
                        ft812Renderer::render(ft812(), rgb);
                        if (ft812Renderer::writePng(name, rgb))
                            printf("tracker-sim: saved %s\n", name.c_str());
                        break;
                    }
                    if (e.key.repeat)
                        break;
                    const int button = buttonFor(key);
                    if (button >= 0)
                    {
                        if (down)
                            hostPlatform().buttons().press(button);
                        else
                            hostPlatform().buttons().release(button);
                    }
                    break;
                }
                case SDL_MOUSEBUTTONDOWN:
                    if (e.button.button == SDL_BUTTON_LEFT)
                    {
                        heldPad = padAt(e.button.x, e.button.y);
                        if (heldPad >= 0)
                            hostPlatform().pads().press(heldPad);
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (e.button.button == SDL_BUTTON_LEFT && heldPad >= 0)
                    {
                        hostPlatform().pads().release(heldPad);
                        heldPad = -1;
                    }
                    break;
                case SDL_MOUSEWHEEL: hostPlatform().turnEncoder((int16_t)(e.wheel.y)); break;
                default: break;
            }
        }

        hostPlatform().update();
        tracker->update();
        // A script runs on the computer's clock here; it ends, the window stays.
        if (script != nullptr && !script->step(hostRuntime::micros() / 1000))
        {
            if (script->failed())
                running = false;
            script = nullptr;
        }
        if (seconds > 0 && std::chrono::steady_clock::now() - started >= std::chrono::duration<double>(seconds))
            running = false;
        if (hostPlatform().powerOffRequested() || hostPlatform().resetRequested())
        {
            printf("tracker-sim: the firmware %s\n",
                   hostPlatform().powerOffRequested() ? "powered off" : "asked for a reset");
            running = false;
        }

        // Draw at the panel's 60 Hz at most, and only redraw the screen when a new list is up.
        const auto now = std::chrono::steady_clock::now();
        if (now - lastPresent >= std::chrono::milliseconds(16))
        {
            lastPresent = now;
            if (ft812().swaps() != shownSwaps)
            {
                shownSwaps = ft812().swaps();
                ft812Renderer::render(ft812(), rgb);
                SDL_UpdateTexture(screen, nullptr, rgb.data(), kScreenW * 3);
            }
            SDL_SetRenderDrawColor(renderer, 16, 16, 15, 255);
            SDL_RenderClear(renderer);
            const SDL_Rect screenRect{ kMargin, kMargin, kScreenW, kScreenH };
            SDL_RenderCopy(renderer, screen, nullptr, &screenRect);

            for (int pad = 0; pad < kPadRows * kPadCols; pad++)
            {
                const int col = pad % kPadCols, row = pad / kPadCols;
                const SDL_Rect r{ kMargin + col * (kPadW + kPadGap), kPadsTop + row * (kPadH + kPadGap), kPadW,
                                  kPadH };
                // Unlit pads are dark rubber; lit ones warm towards white with the LED level (0-31).
                const float level = std::min(1.0f, hostPlatform().leds().brightness(pad) / 31.0f);
                const auto mix = [&](int off, int on) { return (Uint8)(off + (on - off) * level); };
                SDL_SetRenderDrawColor(renderer, mix(38, 242), mix(37, 230), mix(35, 200), 255);
                SDL_RenderFillRect(renderer, &r);
                if (hostPlatform().pads().isButtonPressed(pad))
                {
                    SDL_SetRenderDrawColor(renderer, 120, 200, 120, 255);
                    SDL_RenderDrawRect(renderer, &r);
                }
            }
            SDL_RenderPresent(renderer);
        }
        else
        {
            // The device's loop never sleeps; a computer's shouldn't spin a core flat out.
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    }

    if (audio != 0)
        SDL_CloseAudioDevice(audio);
    printf("tracker-sim: ran %.1f s: %llu audio blocks, %u display lists shown\n",
           std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(),
           (unsigned long long)hostRuntime::blocksRendered(), ft812().swaps());
    SDL_DestroyTexture(screen);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
