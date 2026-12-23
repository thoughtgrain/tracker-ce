# Mutable Instruments code

This is part of Clouds and of stmlib, by Emilie Gillet, from
[pichenettes/eurorack](https://github.com/pichenettes/eurorack) and
[pichenettes/stmlib](https://github.com/pichenettes/stmlib). Both are MIT-licensed; every
file carries its notice.

The looper uses Clouds' granular mode as one of the Mod send's effects (`source/engine/Clouds.cpp`, which
says what it takes and what it leaves out). I copied only the files that mode needs:

- `clouds/dsp/`: the recording buffer, the grain, the grain player, the diffuser and the small
  engine the diffuser is written in. Not the module's reverb: the cloud goes on into the
  looper's own.
- `clouds/resources.*`: the module's lookup tables.
- `stmlib/`: the filters, the pitch tables, the random numbers and a few helpers.

The files are as they came, with one change: `lut_window` in `clouds/resources.cc` has one
more entry at its end. The grain's envelope reads the entry after the one it wants, scaled by
zero, and at the top of the window that read was one float past the table. On the module that
is harmless; in the looper's host tests the sanitizer stops on it.

"Mutable Instruments" and "Clouds" are their maker's names. This is their published code in
somebody else's firmware, not a Mutable Instruments product.
