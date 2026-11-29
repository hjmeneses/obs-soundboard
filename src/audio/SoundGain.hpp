#pragma once

#include <obs.hpp>

/* Internal audio filter that the soundboard puts on each of its players: it
 * applies the per-sound volume and does the fade out of "Stop all", without
 * touching the source's own volume (the mixer fader). */

#define SOUND_GAIN_FILTER_ID "soundboard_sound_gain"

void SoundGainRegister();

/* Finds the gain filter on the source or adds it as the first filter. */
obs_source_t *SoundGainGet(obs_source_t *source);

/* Sets the gain at once (fade_ms == 0) or ramps to it over fade_ms. */
void SoundGainSet(obs_source_t *source, float gain, uint32_t fade_ms = 0);

/* Current gain (after any ramp in progress). */
float SoundGainCurrent(obs_source_t *source);
