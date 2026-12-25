// SPDX-License-Identifier: GPL-2.0-or-later
// The DOS runtime: a 32-bit protected-mode DOS program (an LE executable a DOS extender ran: DOS/4GW, CauseWay),
// lifted. This runtime is its extender (DPMI, int 31h; DOS calls with 32-bit pointers), DOS (int 21h, files on the
// app's drive), the BIOS (int 10h, 16h, 1Ah; the mouse driver, int 33h) and the PC's hardware it programs directly:
// the VGA (mode 13h at 0xA0000, the palette), the PIT and the PIC (the timer's interrupt), the keyboard controller.
// Memory: guest addresses are linear addresses; the first megabyte is the guest's (tools/build-app.sh gives a DOS app
// no runtime stack there), the program's objects sit above it (crates/lifter/src/dos.rs), DPMI memory comes from
// the runtime's heap.
#pragma once
#include "rt.h"

#define SEL_CODE 0x08      // the selectors the lifter's fixups use (dos.rs)
#define SEL_DATA 0x10
#define SEL_PSP 0x18       // the program segment prefix, and the environment
#define SEL_ENV 0x20
#define SEL_ZERO 0x28      // flat, for the first megabyte (what DOS/4GW calls its "0-4 GB" selector)

// ---- memory below 1 MiB (start.c) ----
#define PSP_LINEAR 0x1000          // the PSP (256 bytes), the environment after it
#define ENV_LINEAR (dos_real ? 0x600 : 0x1100)   // (a real-mode program is loaded right after its PSP)
#define DTA_DEFAULT (PSP_LINEAR + 0x80)
#define DOS_HEAP_LO 0x10000        // conventional memory DPMI 0100h hands out, in paragraphs
#define DOS_HEAP_HI 0x9F000
#define BDA(off) (0x400 + (off))   // the BIOS data area

// ---- selectors (seg.c) ----
typedef struct { u32 base, limit; u16 rights; u8 used; } Desc;
#define DESCS 2048
extern Desc dos_desc[DESCS];
u16 dos_sel_alloc(u32 count);              // `count` consecutive selectors (data, base 0, limit 0), or 0
void dos_sel_free(u16 sel);
u32 dos_sel_base(u16 sel);
u16 dos_sel_for_segment(u16 seg);          // DPMI 0002h: the same selector for the same real-mode segment
void dos_seg_init(Cpu *c);

// ---- the registers of a real-mode call (DPMI 0300h's structure) as the services see them ----
typedef struct { u32 edi, esi, ebp, reserved, ebx, edx, ecx, eax; u16 flags, es, ds, fs, gs, ip, cs, sp, ss; } RealRegs;
// the BIOS's and the drivers' services, called from the program's `int` and from DPMI 0300h
void dos_int10(Cpu *c, RealRegs *r, int pm);
void dos_int16(Cpu *c, RealRegs *r);
void dos_int1a(Cpu *c, RealRegs *r);
void dos_int33(Cpu *c, RealRegs *r, int pm);
void dos_int2f(Cpu *c, RealRegs *r);
void dos_int21(Cpu *c, Flags *f);          // int21.c: DOS, with protected-mode pointers (DS:EDX...)
void dos_int21_real(Cpu *c, RealRegs *r);  // and the few a program asks through DPMI 0300h (real-mode pointers)
void dos_int31(Cpu *c, Flags *f);          // dpmi.c

// ---- interrupts (irq.c) ----
typedef struct { u16 sel; u32 off; } FarPtr;
extern u32 dos_blob_home, dos_blob_size;   // the loaded driver that runs (blob.c), 0: the program
extern FarPtr dos_pm_vec[256];            // protected-mode vectors (DPMI 0204h/0205h, int 21h 25h/35h)
extern u32 dos_real_vec[256];             // real-mode vectors seg:off (DPMI 0200h/0201h): kept, not called
#define STUB_BASE 0xFFFF0000u              // a vector nobody set: its default handler (rt_call sees these addresses)
int dos_is_stub(u32 off);
void dos_stub(Cpu *c, u32 off);            // a default handler, entered as a far call with flags (it returns as iretd does)
void dos_irq_init(void);
void dos_call_vector(Cpu *c, u32 vector);  // the program's handler as an interrupt calls it: flags, CS, EIP pushed
extern int dos_if;                         // the interrupt flag
void dos_key_scan(u8 code);                // a byte from the keyboard (input.c's events become these)
u8 dos_key_port60(void);
extern u64 dos_ticks;                      // the PIT's channel 0 interrupts so far

// ---- the VGA (vga.c) ----
void dos_vga_set_mode(u32 mode);
u32 dos_vga_mode(void);
u32 dos_vga_in(u16 port);
void dos_vga_out(u16 port, u8 v);
void dos_vga_present(void);                // the frame as it is now in video memory, to the page
void dos_vga_frame_due(void);              // called from the poll: presents at 60 frames a second of the app's clock
extern u8 dos_pal[256][3];
void dos_vga_vbe(u32 mode, u32 w, u32 h);        // a VESA mode's picture, and where it is in guest memory
void dos_vga_vbe_start(u32 at, u32 pitch);
void dos_vbe(RealRegs *r, u32 at);         // int 10h AH = 4Fh (vbe.c)
void dos_vbe_off(void);

// ---- the mouse (bios.c) ----
void dos_mouse_poll(void);

// ---- files (int21.c) ----
void dos_files_init(void);
void dos_path(const char *in, char *out, size_t cap);   // a DOS path -> the app's file system's (vfs.h)

// ---- sound (sb.c) ----
u32 dos_sb_in(u16 port);
void dos_sb_out(u16 port, u8 v);
u32 dos_dma_in(u16 port);
void dos_dma_out(u16 port, u8 v);
void dos_sb_init(void);
int dos_sb_irq(void);                      // an IRQ the card raised that its handler has not acknowledged
extern u16 dos_sb_base; extern int dos_sb_line;   // the card's port and IRQ
const char *dos_blaster(void);             // the environment's BLASTER
int dos_dma_byte(int channel, u8 *out); int dos_dma_word(int channel, u16 *out);   // the next one of a channel's transfer; 0: masked
u32 dos_opl_in(u16 port); void dos_opl_out(u16 port, u8 v);   // the FM chip at 388h (opl.c)
// the Sound Blaster 16 (sb16.c), when the recipe's run.blaster names one
extern int dos_sb16;
void dos_sb16_init(int dma8, int dma16);
u32 dos_sb16_in(u16 port); void dos_sb16_out(u16 port, u8 v);
int dos_sb16_run(u64 now); int dos_sb16_irq(void);
float dos_sb16_fm_gain(int right);         // what its mixer leaves of the FM chip's sound

extern const char *dos_exe;                // the program's file in the app's folder
const char *dos_folder(void);              // the app's folder as DOS names it, without a drive: "\\DAGGER", or "" for the root

// ---- a 16-bit program in real mode (real.c; the lifted code's side is real.h) ----
extern int dos_real;                       // segments are paragraphs, offsets 16 bits, and the interrupt table is at 0
extern u32 d16_ip;                         // ... and where in CS it goes on
int d16_present(void);                     // the lifted program is one
void d16_start(Cpu *c, int argc, char **argv) __attribute__((noreturn));
void d16_vector(Cpu *c, u32 n);            // the program's handler of an interrupt, run to its iret
void dos_irq_default(Cpu *c, u32 n);       // what the BIOS does at a vector nobody set (irq.c)
void dos_low_memory(int argc, char **argv);   // the BIOS's data area, the PSP, the environment (start.c)
void dos_smc_init(void);
void dos_mem_program(u32 paragraphs);      // the program's own block of memory, its PSP in it (int21.c)
u16 dos_mem_end(void);                     // the first paragraph after it
#define OFF(r) (dos_real ? (u32)(u16)R[r] : (u32)R[r])   // an offset in a register
void dos_exit(u32 code) __attribute__((noreturn));
int dos_strict(void);                      // SW_STRICT=1: a service not answered stops the app
#define DOS_LOG(...) do { if (rt_trace) rt_log(__VA_ARGS__); } while (0)
