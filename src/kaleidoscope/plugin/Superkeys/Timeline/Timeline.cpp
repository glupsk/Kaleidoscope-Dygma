/* Timeline - Timeline support for Kaleidoscope.
 * Copyright (C) 2025 Dygma Lab S.L.
 *
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, version 3.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <http://www.gnu.org/licenses/>.
 */
#include "Timeline.h"
#include "Superkeys/Superkey/Superkey.h"
#include "Superkeys/Actions/ActionsDriver.h"

#define LOG_TIMELINE 0

Timeline::Timeline() : count(0)
{
    Utils::TimelineEntry emptyEntry =
    {
            Key(0xFFFF), // Invalid key
            KeyAddr(0xff, 0xff), // Invalid address
            Utils::KeyType::NONE, // Type
            nullptr // context
    };

    for (uint8_t i = 0; i < MAX_ENTRIES; i++)
    {
        entries[i] =emptyEntry;
    }
}

bool Timeline::add(const Utils::TimelineEntry& entry)
{
    if (count < MAX_ENTRIES && !key_is_present(entry) )
    {
        bool is_normal = (entry.type == Utils::KeyType::NORMAL);

        // A key that may overtake a waiting superkey (a layer key, see
        // ActionsDriver::key_can_interrupt()) is never held back: keys pressed
        // after it would be looked up on the old layer. Any other key queues
        // behind the keys already held back, or it would reach the host first.
        bool may_overtake = is_normal && !ActionsDriver::key_can_interrupt(entry.key);
        bool must_wait = is_normal && !may_overtake && has_held_back_key();

       // NRF_LOG_DEBUG("*************Adding Key to timeline: *************");
        entries[count++] = entry;
#if LOG_TIMELINE
        for (uint8_t i = 0; i < count; i++)
        {
            NRF_LOG_DEBUG("Entry %d: Key: %d, Type: %d", i, entries[i].key.getRaw(), static_cast<int>(entries[i].type));
        }
#endif
        bool hold_back = check_interruptions() || must_wait;

        if (is_normal && (may_overtake || !hold_back))
        {
            // The caller lets this key through to the host now, so it must not
            // stay here: process_superkeys_in_order() would press it a second
            // time once the superkeys ahead of it finish, typing "( (" for " (".
            // It is the newest entry, so dropping it is just this.
            count--;
            return false;
        }
        return hold_back;
    }
    return false;
}

bool Timeline::key_is_present( Utils::TimelineEntry entry_key )
{
    for (uint8_t i = 0; i < count; i++)
    {
        // A key that went up while held back no longer blocks a new press of
        // the same key: that press is a new entry, queued after it.
        if (entries[i].released)
        {
            continue;
        }

        if (entries[i].key == entry_key.key && entries[i].addr == entry_key.addr)
        {
            return true;
        }
    }
    return false;
}

void Timeline::remove(const KeyAddr& addr) // We use the address because superkeys can change its key in runtime.
{
#if LOG_TIMELINE
    NRF_LOG_DEBUG("*************Removing Key from timeline: *************:");
#endif
    for (uint8_t i = 0; i < count; i++)
    {
        if (entries[i].addr == addr)
        {
            remove_at(i);
            return;
        }
    }
#if LOG_TIMELINE
    for (uint8_t i = 0; i < count; i++)
    {
        NRF_LOG_DEBUG("Entry %d: Key: %d, Type: %d", i, entries[i].key.getRaw(), static_cast<int>(entries[i].type));
    }
#endif
}

bool Timeline::check_interruptions()
{
    if (count < 2) return false;

    bool interruptionOccurred = false;

    // We start from the end towards the beginning to respect the order of key presses
    for (int i = count - 2; i >= 0; i--)
    {
        Utils::TimelineEntry& prev = entries[i];
        Utils::TimelineEntry& curr = entries[i + 1];

        if (prev.type == Utils::KeyType::SUPERKEY)
        {
            Superkey* sk_prev = static_cast<Superkey*>(prev.context);

            if (curr.type == Utils::KeyType::NORMAL || curr.type == Utils::KeyType::SUPERKEY)
            {
                bool interrupt_result = sk_prev->interrupt(curr.key, curr.addr);

                // interrupt_result=true means the superkey was interrupted and marked as released.
                // However, we should NOT remove it from the timeline yet because it hasn't finalized.
                // The superkey will be removed when disable() is called after timeout().
                // So we just mark that an interruption occurred but don't remove the entry.
                if (interrupt_result)
                {
                    interruptionOccurred = true;
                    // Don't remove or restart - let the superkey finalize in its run() cycle
                }
            }
        }
    }

    return interruptionOccurred;
}

void Timeline::process()
{

}

void Timeline::process_superkeys_in_order()
{
    // Process entries in timeline order (oldest to newest)
    // CRITICAL: Only allow ONE entry to finalize per cycle to preserve order
    // Process both superkeys and normal keys to maintain chronological order
    
    // Process from oldest to newest (forward iteration)
    uint8_t i = 0;
    while (i < count)
    {
        if (entries[i].type == Utils::KeyType::SUPERKEY)
        {
            Superkey* sk = static_cast<Superkey*>(entries[i].context);
            if (sk != nullptr && sk->is_enable())
            {
                uint8_t count_before = count;
                sk->run();
                
                // If the superkey called disable() and removed itself from timeline,
                // count decreased and all entries shifted left.
                if (count < count_before)
                {
                    // CRITICAL: Stop processing after first finalization
                    // This ensures entries finalize in separate cycles, preserving order
                    break;
                }
            }
        }
        else if (entries[i].type == Utils::KeyType::NORMAL)
        {
            // Normal key: check if there are any superkeys before it
            bool has_prev_sk = false;
            for (int j = i - 1; j >= 0; --j)
            {
                if (entries[j].type == Utils::KeyType::SUPERKEY)
                {
                    has_prev_sk = true;
                    break;
                }
            }
            
            if (!has_prev_sk)
            {
                // No superkeys before this normal key, send it now

                if (entries[i].press_replayed)
                {
                    // The key went up while held back, and its press went out
                    // last cycle: send its release, so it reaches the host as
                    // a tap and plugins further on see it end.
                    handleKeyswitchEvent(entries[i].key, entries[i].addr, WAS_PRESSED | INJECTED);
                    remove_at(i);
                    break;
                }

                // Inject the key press
                delivering_held_back_key_ = true;
                handleKeyswitchEvent(entries[i].key, entries[i].addr, IS_PRESSED | INJECTED);
                delivering_held_back_key_ = false;

                if (entries[i].released)
                {
                    // Its release follows next cycle; the entry stays until then,
                    // so keys behind it keep waiting.
                    entries[i].press_replayed = true;
                }
                else
                {
                    // Remove from timeline
                    remove_at(i);
                }

                break;
            }
        }
        i++;
    }
}

bool Timeline::has_previous_superkey_pending(const KeyAddr& addr) const
{
    // Find the index of the entry with the given address
    int8_t idx = -1;
    for (uint8_t i = 0; i < count; ++i)
    {
        if (entries[i].addr == addr)
        {
            idx = static_cast<int8_t>(i);
            break;
        }
    }

    if (idx <= 0)
    {
        return false;
    }

    
    // Scan backwards to see if there is any earlier SUPERKEY in the timeline
    // If a superkey is in the timeline, it's still pending regardless of enabled state
    // because it will be removed from timeline when fully processed
    for (int j = idx - 1; j >= 0; --j)
    {
        if (entries[j].type == Utils::KeyType::SUPERKEY)
        {
            Superkey* sk = static_cast<Superkey*>(entries[j].context);
            if (sk != nullptr)
            {
                return true;
            }
        }
    }
    return false;
}

bool Timeline::has_pending_superkey() const
{
    for (uint8_t i = 0; i < count; ++i)
    {
        if (entries[i].type != Utils::KeyType::SUPERKEY ||
            entries[i].context == nullptr)
        {
            continue;
        }

        // A superkey held past its hold timeout has already emitted its hold
        // action and stays in the timeline only until it is released. Its
        // outcome is settled, so it is not pending.
        const Superkey* sk = static_cast<const Superkey*>(entries[i].context);
        if (!sk->is_holded())
        {
            return true;
        }
    }
    return false;
}

bool Timeline::is_held_back(const KeyAddr& addr) const
{
    for (uint8_t i = 0; i < count; ++i)
    {
        if (entries[i].type == Utils::KeyType::NORMAL && !entries[i].released && entries[i].addr == addr)
        {
            return true;
        }
    }
    return false;
}

void Timeline::release(const KeyAddr& addr)
{
    // Still held back: keep its place, so it is typed when its turn comes.
    // Removing it here, as before, lost the key.
    for (uint8_t i = 0; i < count; ++i)
    {
        if (entries[i].type == Utils::KeyType::NORMAL && !entries[i].released && entries[i].addr == addr)
        {
            entries[i].released = true;
            return;
        }
    }

    for (uint8_t i = 0; i < count; ++i)
    {
        if (entries[i].type == Utils::KeyType::SUPERKEY && entries[i].addr == addr)
        {
            remove_at(i);
            return;
        }
    }
}

bool Timeline::has_held_back_key() const
{
    // add() drops every regular key it does not hold back, so any NORMAL entry
    // is one still waiting for its turn.
    for (uint8_t i = 0; i < count; ++i)
    {
        if (entries[i].type == Utils::KeyType::NORMAL)
        {
            return true;
        }
    }
    return false;
}

void Timeline::remove_at(uint8_t index)
{
    for (uint8_t j = index; j < count - 1; j++)
    {
        entries[j] = entries[j + 1];
    }
    count--;
}

Timeline timeline; // Global instance of Timeline
