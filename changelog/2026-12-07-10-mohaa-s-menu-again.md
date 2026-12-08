---
title: MOHAA's demo reaches its menu again
---
Medal of Honor: Allied Assault's demo stopped in its menu: "indirect call or jump to 0x4e794e, which is no lifted
function". A switch there has x87 code between its compare and its branch (`cmp eax,5; fild; ...; ja; jmp
[eax*4+table]`), and the lifter took every x87 instruction for one that writes the flags, so the compare was not
the switch's guard and the table had no bound. The check that did so came with a fix for Doom on 2026-12-04; no test
that runs without the game's files has such a switch. One has now (a unit test of the lifter).

- **The lifter** looks at the arithmetic flags only when it asks what an instruction does to a compare's result:
  MOHAADemo.exe has its 159 jump tables again, and 9 indirect jumps left where it had 12.
- **The changelog's page** had not been built since the store's entry (2026-12-06), whose release holds one picture
  named `poster.png`: the page's build took that name for a video's poster only, and stopped. It shows it now.
- **`tests/run.sh memory64`** linked lifted code with stand-ins for the runtime's functions, and had none for the one
  a counting loop calls since this morning (`rt_again`): it did not link. It has.
- **Still open**: on the virtual clock the level's first sound drops out in about one run in three (the frames
  counted differ from run to run too), which fails the comparison with Wine's recording when it happens. With the
  clock's rule for threads of pull request #209 six runs of six were the same, and within 0.2 dB of Wine's.
