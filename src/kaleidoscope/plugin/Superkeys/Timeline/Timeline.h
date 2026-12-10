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
#ifndef NRF_NEURON_TIMELINE_H
#define NRF_NEURON_TIMELINE_H
#include "Superkeys/includes.h"

class Timeline
{
public:
    Timeline();
    static constexpr uint8_t MAX_ENTRIES = 10;

    bool add(const  Utils::TimelineEntry& entry);
    void remove(const KeyAddr& addr);
    void process();
    
    // Process all superkeys in timeline order (from oldest to newest)
    void process_superkeys_in_order();
    
    // Returns true if there is any SUPERKEY entry in the timeline that
    // appears before the entry at the provided address, and is still active.
    bool has_previous_superkey_pending(const KeyAddr& addr) const;

    // Returns true if there is any SUPERKEY entry in the timeline whose outcome
    // is still undecided. A superkey already resolved as a hold does not count,
    // even though it stays in the timeline until released. Unlike
    // has_previous_superkey_pending(), this is not relative to an address, so
    // it can answer "is a superkey in flight right now?" for plugins that run
    // before keyRoleManager and would otherwise hide keys from the timeline.
    bool has_pending_superkey() const;

    // Returns true if the regular key at this address is held back, waiting
    // for process_superkeys_in_order() to press it. Until then its held events
    // must stay out of the report, or the host would get the key early, and
    // then again from the replay.
    bool is_held_back(const KeyAddr& addr) const;

    // A regular key at this address went up. If it is still held back, its
    // entry stays, marked released, so the key is still typed, as a tap, when
    // its turn comes. Otherwise the superkey entry at this address is removed,
    // as remove() did before: a superkey held into its hold action is looked
    // up as that action, so its release arrives here as a regular key.
    void release(const KeyAddr& addr);

    // Is process_superkeys_in_order() pressing a regular key it held back,
    // right now? That press is injected, which plugins ahead of keyRoleManager
    // otherwise ignore. One that let the key through as an ordinary key only
    // because a superkey was undecided can ask this and take the key back.
    bool is_delivering_held_back_key() const { return delivering_held_back_key_; }

private:

    Utils::TimelineEntry entries[MAX_ENTRIES];
    uint8_t count = 0;

    // Set while process_superkeys_in_order() presses a held-back key.
    bool delivering_held_back_key_ = false;

    bool check_interruptions();
    bool key_is_present( Utils::TimelineEntry key );
    bool has_held_back_key() const;
    void remove_at(uint8_t index);
};
extern Timeline timeline;

#endif //NRF_NEURON_TIMELINE_H
