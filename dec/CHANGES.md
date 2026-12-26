libavc v1.11.1 (Ittiam / Android, Apache-2.0, commit 95ad054), decoder and common code only, changed to fit a Pico 2 W:
smaller tables and buffers, no picture borders (edge pixels made when needed), decoded pictures handed out through
`app_frame`, one shared motion-vector buffer of two macroblock rows (above, current). For B pictures each picture keeps its "did not move" flags, and the last two
reference pictures a small copy of their motion (4 blocks per macroblock, 6 bytes each; `ps_col_save`): enough because
YouTube sets direct_8x8_inference. `app_row` is called before each macroblock row is written, so the player can hold it.
The compressed picture is read in place (its two copies, 23 KB, are gone): the caller's buffer is changed by a decode.
Prediction, averaging, edge smoothing (strength 1 to 3) and the 4x4 transform are rewritten with `fast.h`: four pixels in one
word (Cortex-M33 DSP instructions; the same sums in C elsewhere). What runs
from RAM (`HOT`, fast.h) is chosen by counting flash cache misses on qemu (a model of the 16 KB cache, decoding real and
made clips): 14 functions, about 9 KB, that halve the misses. Before, the marked ones were linked in flash.
The start states of the 460 CABAC contexts are computed from m and n of the standard; the ready-made table for every QP (95,680 bytes) is gone.
Macroblocks are rebuilt in groups of 4 (edges are still smoothed a whole row at a time), so the coefficient and prediction
buffers no longer hold a row: two rows of edge data, one "did not move" byte per macroblock, smaller structs, the two
predictions of a B block kept as bytes, 8 display buffers at most. Beside its pictures the decoder takes 50,656 bytes for a
256x144 video (was 112,848), all from what picoos lends; the pictures are the same, bit for bit.
