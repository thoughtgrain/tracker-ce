#include "NamePage.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
// Codes above the letters: what the last pads of the bottom row do.
enum : char
{
    kKeySpace = ' ',
    kKeyRub = 1,
    kKeyCase = 2,
    kKeyOk = 3,
};
constexpr char kKeys[kTracks][12] = {
    { '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '+' },
    { 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '(', ')' },
    { 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', '.', '&', '#' },
    { 'Z', 'X', 'C', 'V', 'B', 'N', 'M', kKeySpace, kKeySpace, kKeyRub, kKeyCase, kKeyOk },
};
void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}
} // namespace

void NamePage::begin(const char* title, char* target, int most)
{
    snprintf(title_, sizeof(title_), "%s", title);
    target_ = target;
    most_ = most < 1 ? 1 : (most > (int)sizeof(text_) - 1 ? (int)sizeof(text_) - 1 : most);
    snprintf(text_, sizeof(text_), "%.*s", most_, target);
    small_ = false;
    pressed_ = -1;
}

void NamePage::type(char letter)
{
    const int length = (int)strlen(text_);
    if (length >= most_ || (letter == ' ' && length == 0))
        return;
    if (small_ && letter >= 'A' && letter <= 'Z')
        letter = (char)(letter + 32);
    text_[length] = letter;
    text_[length + 1] = 0;
}

void NamePage::rub()
{
    const int length = (int)strlen(text_);
    if (length > 0)
        text_[length - 1] = 0;
}

void NamePage::done(Ui& ui, bool keep)
{
    if (keep && target_ != nullptr)
    {
        // No spaces left hanging off the end: the name goes into a text file, a line each.
        int length = (int)strlen(text_);
        while (length > 0 && text_[length - 1] == ' ')
            text_[--length] = 0;
        snprintf(target_, (size_t)most_ + 1, "%s", text_);
        ui.named = true;
    }
    ui.go = Ui::kGoBack;
}

bool NamePage::pad(Ui& ui, int row, int column, bool down)
{
    if (row < 0 || row >= kTracks || column < 0 || column >= 12)
        return false;
    if (!down)
    {
        pressed_ = -1;
        return true;
    }
    pressed_ = (int8_t)(row * 12 + column);
    const char code = kKeys[row][column];
    if (code == kKeyRub)
        rub();
    else if (code == kKeyCase)
        small_ = !small_;
    else if (code == kKeyOk)
        done(ui, true);
    else
        type(code);
    return true;
}

bool NamePage::padLeds(Ui&, uint8_t level[kTracks][12])
{
    for (int r = 0; r < kTracks; r++)
    {
        for (int c = 0; c < 12; c++)
        {
            const char code = kKeys[r][c];
            level[r][c] =
              r * 12 + c == pressed_
                ? led::kBright
                : (code == kKeyOk ? led::kLit
                                  : (code < ' ' || code == ' ' ? led::kLit : led::kDim));
        }
    }
    return true;
}

bool NamePage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    switch (index)
    {
        case 0: done(ui, false); return true;
        case 2: small_ = !small_; return true;
        case 4: type(' '); return true;
        case 5: rub(); return true;
        case 6: text_[0] = 0; return true;
        case 7: done(ui, true); return true;
    }
    return false;
}

// The encoder rubs out and, turned the other way, repeats the last letter: enough to fix a
// slip without looking for the pad.
bool NamePage::encoder(Ui&, int delta)
{
    const int length = (int)strlen(text_);
    if (delta < 0)
        rub();
    else if (length > 0)
        type(text_[length - 1]);
    return true;
}

void NamePage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    // The name, with the Tracker's underline where the next letter goes.
    g.colour(colour::kPanel);
    g.rect(19, 40, 762, 44);
    g.colour(colour::kWhite);
    g.text(kFontLight17, 34, 52, text_);
    const int at = 34 + g.textWidth(kFontLight17, text_);
    if ((int)strlen(text_) < most_ && (ui.nowMs / 400) % 2 == 0)
        g.rect(at + 2, 72, 12, 2);
    char count[16];
    snprintf(count, sizeof(count), "%d / %d", (int)strlen(text_), most_);
    g.colour(colour::kLabel);
    g.text(kFontRegular12, 766, 56, count, kRight);

    constexpr int kCell = 64, kTall = 70, kLeft = 19, kTop = 98;
    for (int r = 0; r < kTracks; r++)
    {
        for (int c = 0; c < 12; c++)
        {
            const char code = kKeys[r][c];
            // The space bar is two pads wide, drawn as one.
            if (code == kKeySpace && c > 0 && kKeys[r][c - 1] == kKeySpace)
                continue;
            const int wide = code == kKeySpace ? 2 * kCell - 6 : kCell - 6;
            const int x = kLeft + c * kCell, y = kTop + r * (kTall + 8);
            const bool down = pressed_ >= 0 && (pressed_ == r * 12 + c ||
                                                (code == kKeySpace && pressed_ == r * 12 + c + 1));
            const bool lit = down || (code == kKeyCase && small_);
            g.colour(lit ? colour::kWhite : colour::kPanel);
            g.rect(x, y, wide, kTall);
            if (!lit)
            {
                g.colour(code == kKeyOk ? colour::kWhite : colour::kMid);
                g.outline(x, y, wide, kTall);
            }
            char word[8];
            if (code == kKeySpace)
                snprintf(word, sizeof(word), "Space");
            else if (code == kKeyRub)
                snprintf(word, sizeof(word), "Delete");
            else if (code == kKeyCase)
                snprintf(word, sizeof(word), "abc");
            else if (code == kKeyOk)
                snprintf(word, sizeof(word), "OK");
            else
                snprintf(word,
                         sizeof(word),
                         "%c",
                         small_ && code >= 'A' && code <= 'Z' ? code + 32 : code);
            g.colour(lit ? colour::kBlack : colour::kWhite);
            g.text(code < ' ' || code == ' ' ? kFontRegular12 : kFontLight17,
                   x + wide / 2,
                   y + (code <= ' ' ? 28 : 24),
                   word,
                   kCentre);
        }
    }
}

void NamePage::labels(Ui&, char text[8][14], bool lit[8])
{
    copyLabel(text[0], "Cancel");
    copyLabel(text[2], small_ ? "ABC" : "abc");
    copyLabel(text[4], "Space");
    copyLabel(text[5], "Delete");
    copyLabel(text[6], "Clear");
    copyLabel(text[7], "OK");
    lit[7] = true;
}
} // namespace looper
