# Sampled guitar and bass (condensed)

Sound banks for the app's `GuitarSampler` (MIDI tracks, rock accompaniment),
made with `tools/guitars/convert_freepats.py` from two sound banks of the
FreePats project (http://freepats.zenvoid.org/). Both are published under
Creative Commons CC0 1.0 (public domain); the licence text is in each folder.

- `FSBS-Direct`: "EGuitar FSBS direct", version 2022-09-11 - an electric
  guitar recorded dry (DI, bridge pickup), 19 sampled pitches from C2 to C#6,
  struck hard and soft, four takes each. Meant to be played through an amp
  model and a cabinet.
- `Picked-Bass-YR`: "Picked Bass YR", version 2019-09-30, samples by Andrea
  Biasior from a Yamaha RBX bass - 13 pitches from E1 to E2.

Changes: every sample starts one millisecond before its attack, is cut after
6 s (guitar) or 4 s (bass) with a fade-out, and stored as 24-bit mono FLAC
(the guitar runs through high-gain amp models, which bring up the noise floor
of 16 bit). The SFZ files keep key range, `pitch_keycenter`, the velocity
layer and the round robin of every region.
