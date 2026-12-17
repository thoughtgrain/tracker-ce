#include "PerformMovesList.h"

#include <string.h>

namespace perform
{

void MovesList::reset(uint16_t pattern)
{
    if (!f_)
        return;
    f_->magic = kMovesMagic;
    f_->version = kMovesVersion;
    f_->count = 0;
    f_->pattern = pattern;
    memset(f_->reserved, 0, sizeof(f_->reserved));
    endRecording();
    restart();
}

bool MovesList::validate() const
{
    if (!f_ || f_->magic != kMovesMagic || f_->version == 0 || f_->version > kMovesVersion || f_->count > kMaxMoves)
        return false;
    for (int i = 1; i < f_->count; i++)
    {
        if (f_->ev[i].tick < f_->ev[i - 1].tick)
            return false;
    }
    for (int i = 0; i < f_->count; i++)
    {
        if (f_->ev[i].kind == kMoveNone || f_->ev[i].kind > kMoveSend)
            return false;
    }
    return true;
}

// FX set and clear on one FX are the same control; so are throw presses and releases.
bool MovesList::sameKey(uint8_t a, uint8_t b)
{
    auto group = [](uint8_t k) { return k == kMoveFxClear ? (uint8_t)kMoveFxSet : k; };
    return group(a) == group(b);
}

MovesList::Key* MovesList::findKey(const PerformMove& m, uint16_t track)
{
    for (Key& k : keys_)
    {
        if (k.used && sameKey(k.kind, m.kind) && k.target == m.target && k.track == track)
            return &k;
    }
    return nullptr;
}

MovesList::Key* MovesList::newKey(const PerformMove& m, uint16_t track)
{
    Key* slot = &keys_[0];
    for (Key& k : keys_)
    {
        if (!k.used)
        {
            slot = &k;
            break;
        }
        if ((uint8_t)(keyClock_ - k.age) > (uint8_t)(keyClock_ - slot->age))
            slot = &k;
    }
    slot->used = 1;
    slot->kind = m.kind;
    slot->target = m.target;
    slot->track = track;
    slot->lastTick = m.tick;
    return slot;
}

void MovesList::endRecording()
{
    for (Key& k : keys_)
        k.used = 0;
}

void MovesList::removeAt(int i)
{
    memmove(&f_->ev[i], &f_->ev[i + 1], (size_t)(f_->count - i - 1) * sizeof(PerformMove));
    f_->count--;
    if (i < cursor_)
        cursor_--;
}

void MovesList::removeKind(uint8_t kind)
{
    for (int i = f_->count - 1; i >= 0; i--)
    {
        if (f_->ev[i].kind == kind)
            removeAt(i);
    }
}

// Removes this key's events with from < tick <= to, wrapping at the pattern end.
void MovesList::removeSpan(const PerformMove& m, uint16_t track, uint16_t from, uint16_t to, uint16_t patternTicks)
{
    const bool wraps = to < from;
    for (int i = f_->count - 1; i >= 0; i--)
    {
        PerformMove& e = f_->ev[i];
        if (!sameKey(e.kind, m.kind) || e.target != m.target)
            continue;
        if (track && !(e.tracks & track))
            continue;
        bool inSpan = wraps ? (e.tick > from && e.tick < patternTicks) || e.tick <= to : (e.tick > from && e.tick <= to);
        if (!inSpan)
            continue;
        if (track)
        {
            e.tracks &= (uint16_t)~track;
            if (e.tracks)
                continue;
        }
        removeAt(i);
    }
}

bool MovesList::insert(const PerformMove& m)
{
    // After any events already on this tick, so one tick replays in the order it was played.
    int i = f_->count;
    while (i > 0 && f_->ev[i - 1].tick > m.tick)
        i--;

    // FX hit on several tracks in the same gesture is one event with several track bits.
    for (int j = i - 1; j >= 0 && f_->ev[j].tick == m.tick; j--)
    {
        PerformMove& e = f_->ev[j];
        if (e.kind == m.kind && e.target == m.target && (m.kind == kMoveFxSet || m.kind == kMoveFxClear))
        {
            if (e.value == m.value)
            {
                e.tracks |= m.tracks;
                return true;
            }
        }
        else if (e.kind == m.kind && e.target == m.target && m.tracks == 0)
        {
            e.value = m.value; // engine controls: the latest value on a tick wins
            return true;
        }
    }

    if (f_->count >= kMaxMoves)
        return false;
    memmove(&f_->ev[i + 1], &f_->ev[i], (size_t)(f_->count - i) * sizeof(PerformMove));
    f_->ev[i] = m;
    f_->count++;
    // Recorded live, so it was heard already: the cursor steps over it.
    if (i < cursor_ || (i == cursor_ && m.tick <= lastTick_ && !restart_))
        cursor_++;
    return true;
}

bool MovesList::record(const PerformMove& m, uint16_t patternTicks)
{
    if (!f_ || patternTicks == 0 || m.tick >= patternTicks)
        return false;
    keyClock_++;

    // Replace what this control did over the span it has just been played across.
    uint16_t trackBits = (m.kind == kMoveFxSet || m.kind == kMoveFxClear) ? m.tracks : 0;
    if (trackBits)
    {
        for (int t = 0; t < 16; t++)
        {
            uint16_t bit = (uint16_t)(1u << t);
            if (!(trackBits & bit))
                continue;
            Key* k = findKey(m, bit);
            uint16_t gap = k ? (uint16_t)((m.tick + patternTicks - k->lastTick) % patternTicks) : 0;
            if (k && gap <= 4 * kTicksPerStep)
                removeSpan(m, bit, k->lastTick, m.tick, patternTicks);
            else
                removeSpan(m, bit, (uint16_t)(m.tick ? m.tick - 1 : patternTicks - 1), m.tick, patternTicks);
            if (!k)
                k = newKey(m, bit);
            k->lastTick = m.tick;
            k->age = keyClock_;
            if (m.kind == kMoveFxClear)
                k->used = 0; // releasing the pad ends the gesture
        }
    }
    else
    {
        Key* k = findKey(m, 0);
        uint16_t gap = k ? (uint16_t)((m.tick + patternTicks - k->lastTick) % patternTicks) : 0;
        if (k && gap <= 4 * kTicksPerStep)
            removeSpan(m, 0, k->lastTick, m.tick, patternTicks);
        else
            removeSpan(m, 0, (uint16_t)(m.tick ? m.tick - 1 : patternTicks - 1), m.tick, patternTicks);
        if (!k)
            k = newKey(m, 0);
        k->lastTick = m.tick;
        k->age = keyClock_;
    }
    return insert(m);
}

} // namespace perform
