#pragma once

class USoundAttenuation;

namespace CombatAcoustics
{
    enum class EReport { Gun, Blast, Contact };

    // Applies to the spectator's mix only. Never changes AI hearing or burst timing.
    void Configure(USoundAttenuation& Asset,EReport Type);
}
