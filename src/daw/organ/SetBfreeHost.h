/* Host side of the setBfree sound core (third_party/setBfree): the pieces of
   the original program that the tone generator, vibrato scanner, overdrive
   and rotary speaker expect around them - the registry of named controls
   (the MIDI controller table of the original), the configuration helpers and
   the global sample rate - reduced to what an embedded instrument needs.

   The engine is used unmodified; this file belongs to JamFoundry. */
#ifndef JAMFOUNDRY_SETBFREE_HOST_H
#define JAMFOUNDRY_SETBFREE_HOST_H

#ifdef __cplusplus
extern "C" {
#endif

/** A registry of named control functions ("upper.drawbar16", "rotary.speed-select", ...). */
void* tobAllocControls (void);
void tobFreeControls (void* controls);
/** Sets a control (0 ... 127) by its setBfree name; returns 0 if no such control exists. */
int tobSetControl (void* controls, const char* name, int value);
/** Applies a line of a setBfree configuration ("osc.x-talk", "whirl.horn.mic.angle", ...) to the
    engine parts that know it; before the parts are initialised. Returns the number of parts that took it. */
int tobConfigure (void* tonegen, void* whirl, void* preamp, const char* key, const char* value);
/** The tone generator and the vibrato read the sample rate from a global while they build their tables. */
void tobSetSampleRate (double rate);

#ifdef __cplusplus
}
#endif
#endif
