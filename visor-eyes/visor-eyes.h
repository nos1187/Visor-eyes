#pragma once
#include <Arduino.h>

enum VisorMood {
  MOOD_IDLE = 0,        // 'I' - Neutral / Idle
  MOOD_HAPPY,           // 'H' - Happy / Amused
  MOOD_ANGRY,           // 'A' - Angry / Annoyed
  MOOD_FLIRTY,          // 'F' - Flirty / Playful
  MOOD_CONFUSED,        // 'C' - Confused / Skeptical
  MOOD_OVERJOYED,       // 'O' - Overjoyed / Manic
  MOOD_DISAPPOINTED,    // 'D' - Disappointed / Deadpan
  MOOD_ACHIEVEMENT,     // 'V' - Gold Achievement Stars
  MOOD_GOLD             // 'G' - Spinning Gold Coins
};

struct EyePose {
  float cx;             // Eye center X
  float cy;             // Eye center Y
  float w;              // Eye width
  float h;              // Eye height
  float topLid;         // Top eyelid coverage (0.0 = open, 1.0 = closed)
  float bottomLid;      // Bottom eyelid squint/smile lift (0.0 = flat, 1.0 = full)
  float browAngle;      // Inner-to-outer brow tilt in degrees
  float cornerRadius;   // Rounded rectangle corner radius
  float pupilScale;     // Glow/core scale multiplier
};
