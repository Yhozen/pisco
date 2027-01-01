#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/run.sh [step...]: the one entry point. Builds the test apps from their sources, then runs the checks.
#   guard    tools/guard.mjs: nothing of an app and nothing private in the repository (docs/plan.md, rule 4). The
#            tracked files, and with a base (GUARD_BASE: CI gives the pull request's; else where HEAD left origin/main)
#            the blobs the commits since it added and their messages, so a file added and removed again is found:
#            an app's binaries and data by their bytes (PE, DXBC, Bink, FMOD's banks, Unreal packages, Inno Setup,
#            cabinets, ELF, Mach-O, wasm, archives, pictures, sound, video, fonts, any file with a zero byte), files
#            over 1 MiB, lifted output and build products, force-added ignored files, home folders and e-mail
#            addresses. What the repository holds on purpose is listed in guard.toml, each with its reason. With
#            patterns of your own (git config pisco.private, .git/pisco-private), those too: tools/pre-push-guard.sh
#            is a hook to copy into .git/hooks. First tests/guard.mjs: the check's cases in temporary repositories.
#            A few seconds
#   steps    tests/steps.sh: tests/step.sh, which runs each step here: a script that breaks fails its step, also when
#            its exit status is 0 (macOS's bash 3.2 does that) or when it goes on after the error; and the parts CI runs
#            are the default steps, each once, and parts.yml runs every part
#   gates    tests/gates.mjs: which gate a pull request must pass before it is merged (docs/merging.md): known lists of files give
#            the gate and the steps they must; each rule of tests/gates.json names files that are there and default steps; the
#            page has the rules as they are; what the workflows may write; and how the merge that broke main is found
#            (tools/recover.mjs), on made-up lines of merges. A second
#   build    pisco's and the lifter's unit tests; hello, threads, bench (cargo) and cxx, dll, switch (llvm-mingw), where tests/regress.sh looks for them;
#            the 32-bit apps: hello again for i686, and fixtures/x87; fixtures/crt64 (64-bit, its C from msvcrt.dll alone)
#   layout   tests/layout.sh: the runtime's files are listed only by the bases, and every one is in some base
#   gen      tests/gen.sh: `pisco gen` writes the bytes the three scripts it replaced wrote (taken from git): every
#            recipe's recipe.gen.c and lifter options, and the import table of every lifted folder in out/ with each
#            base's runtime and each recipe's (the scripts fetched from git when the clone lacks them)
#   pagebuild  tests/pagebuild.mjs: pisco built for wasm32-wasip1 (docs/folded.md#bp1-pisco-in-phases) and run in Node's
#            WASI: `pisco page prepare` for hello32, then each later phase with its jobs run as the tab will run them
#            (the link from `clang -###`'s wasm-ld line): the image is pisco build's (the same manifest digest).
#            Then tests/pagebuild-builder.mjs (docs/folded.md#bp2-builder-in-a-page): hello32 built by web/builder/ with
#            the bundle's compiler (below) in Node and in headless Chrome, each stopped after a piece and built again
#            from what was kept; with clang-wasm its manifest digest pisco build's, with YoWASP's clang its file layers,
#            drive.json and config (the compiler aside) pisco build's; its 7 checks pass (in
#            Chrome, played from OPFS by the player); and
#            Stockfish's and the PS5 demo's programs lifted by lifter.wasm as natively (PAGEBUILD_STOCKFISH and
#            PAGEBUILD_PS5: their zips). The builder's compiler is COMPILER: clang-wasm (default; BP4, fetched by
#            tools/setup-toolchain.sh clang-wasm, or CLANG_WASM), whose image must have pisco build's manifest digest, or
#            yowasp (@yowasp/clang from npm, fetched once by tools/builder-bundle.sh).
#            Skipped without the target (tools/setup-toolchain.sh rust). CLANG_WASM=<clang-wasm.wasm> (BP4: tools/setup-toolchain.sh
#            clang-wasm): tests/pagebuild.mjs runs its clang and wasm-ld jobs with that module in Node's WASI, and says the times
#   spec     tests/spec.sh: the specification (docs/spec/) lists what pisco knows, and pisco refuses what it does not
#   store    tests/store.sh: hello32 installed by name into a store of its own, run from another folder, a base's
#            layer shared by two apps, and removed without what the other uses
#   bigapp   tests/bigapp.sh: an app of gigabytes (docs/images.md#large-apps; BIGAPP_MB, 3072 MiB), made on the fly in
#            $TMPDIR and removed: built (its tree digest, the builder's peak memory and disk, its layer taken again
#            unchanged), read back whole and by ranges by fixtures/bigread in Node and, with Chrome, in pisco open's page
#            and web-export's; config.ini written and read back. Skipped without llvm-mingw or 3 times its size free
#   servecache  tests/serve-cache.mjs: what tools/serve.mjs tells the browser to keep: nothing of a folder given to it
#            (no-store, whole and by Range; and not compressed), a file named by its hash for good, the page checked
#            each time; a Range of a file named by its hash has the hash as its validator
#   bigfile  tests/big-file.sh: a file of 7.66 GB (a hole with marks, under 1 MiB on the disk; made here, removed after)
#            in an app run from a folder: read around 2 GiB, 4 GiB and its end by position and by overlapped reads,
#            and its size and place by each call that tells them; in Node and, with Chrome, in the page
#   pagereads  tests/page-reads.sh: what the page asks a web server for when an app run from a folder reads its files:
#            fixtures/bigread in headless Chrome, with a server between that counts. A file above 1 MiB by ranges, only
#            the pieces the reads touch and each once; the bytes across two pieces, in the last, past the end; a server
#            that does not do ranges; a file cut short and one removed while the app runs; a film read a little at a
#            time from a server 250 ms away: the program waits where it starts, not at each piece. Before it, in Node,
#            what web/browser/ahead.js reads ahead and what it refuses. Needs Chrome
#   stops    tests/page-stops.sh: what a long frame of the page waited for (&hitches=, docs/rendering.md#a-long-frame-named),
#            and waits that are gone: first the log's sums in Node (tests/stops.mjs), then fixtures/d3d11-pipes in headless
#            Chrome through a server that answers for shaders' files 600 ms late: no request for a shader the page can
#            translate, files of another translation beside the app left alone, files used for a shader it cannot
#            translate; a frame held up by a file, a pipeline, a compute pipeline, a count, a texture read back, each named; 12
#            compute pipelines asked for together; the record of pipelines given out. PARTS=<part>,...: some of them.
#            6 minutes (three runs: 321, 342 and 527 s). Needs Chrome
#   debugrun tests/debug-run.mjs: a debug run's files (SW_DEBUG_RUN, docs/debug-runs.md): each frame's time once and right, a sample
#            that ends early, a run cut short, a full disk, nobody's name in them, and what tools/debug-run.mjs reads. A second
#   debugsend  tests/debug-send.mjs: a debug run on its way (docs/debug-runs.md): the names and addresses; the collector
#            (tools/debug.mjs collect) answers tests/debug-addresses.json as the Worker does (cloud/apps/debug/test/debug.test.ts
#            sends it the same table), keeps a file once and leaves nothing of a sender that went away; a run's files go to their
#            places in order and once, what a place puts off is asked again and what it refuses is not; the launcher with a program
#            made up there and with the host: its log with each line's time, its marks, its end, a file added, nobody's name;
#            tools/debug.mjs and tools/debug-run.mjs as a person types them (a run sent, the places a run was started for, send,
#            collect passing on, what is wrong said in a line), a signal passed on, a reader of its output that goes away; the
#            computer's power as its own tools say it. Ten seconds
#   debugkit tests/debug-kit.mjs: a test for another computer (docs/debug-runs.md#a-kit): a program run many times against the
#            lines it must print; a steps file, and what is wrong in one said with its step; its steps as debug runs, tagged by
#            session; the kit made of it, unpacked in another folder and run there by its own files, its runs at a collector,
#            which hands the archive out and nothing else of the disk; Node for a kit as packaging/toolchain.lock names it.
#            Nothing is fetched. Twenty seconds
#   debugpage tests/debug-page.mjs: a debug run of a game in a page (docs/debug-runs.md#a-game-in-a-page): the page's recorder
#            with a place made up (its files in order and once, the power, the marks, the log in parts, a place that puts off,
#            refuses, has the run already or gives no answer, a page that is hidden, left or stopped, what its address has
#            wrong), and with the page's own server (tools/serve.mjs --runs: as a kit has it too, and a folder it would serve
#            back), whose run the reader reads. No browser: the page's half runs in Node. The page itself with a run is in
#            the chrome step
#   node     tests/regress.sh: every app in Node (XCL's app and Stockfish too when their files are there)
#   bench    the benchmark app's checksums against the same work built natively; its five times said with the load
#            average, and kept in out/bench.txt
#   order    fixtures/order: two threads, one writes data and then a flag, the other reads the flag and then the data. The
#            program lists the instructions that rely on their order, as Visual C++'s do (docs/spec/platforms/windows.md):
#            the data is never older than the flag, every form such an instruction can have gives what it did, and the
#            lifter says how many it wrote as atomic ones. Without the list it is said how often it goes wrong here
#   loops    fixtures/loops, as a 64-bit and a 32-bit program: what the speed work must keep right (docs/speed.md).
#            A carry and a direction flag kept across a loop that enters its function again, with and without a
#            call inside the loop, loops in a loop with a call, a loop through a switch, qsort with the program's
#            comparison, calls through pointers, comparisons of each width, the high half of a product, SSE's
#            multiply-adds and register copies, the masks of comparisons with zero: each line must be what the same source
#            prints built for this machine (fixtures/loops/expected.txt), also with the compiler flag the recipes of
#            large programs name; the lifted C must hold a loop that keeps its flags, and the
#            lifter must say a loop with a call inside counts its rounds
#   insn     tools/proofs/x86/native.sh: 2,931 instruction forms (tools/proofs/x86/gen.py: 1,528 integer ones,
#            1,403 of SSE to SSE4.2, AVX, AVX2 and FMA: moves, bitwise, float arithmetic, compares, conversions, also
#            under other MXCSR modes, integer arithmetic, shifts, packs, shuffles, permutes, dot products, string
#            compares, crc32, fused multiply-adds; VEX.128 and VEX.256) assembled, lifted, and run on this machine's CPU from 2,000 states each
#            (registers, YMM0-15, MXCSR), against the lifted C with the real rt/cpu.h and against x86spec.h and
#            x86sse.h, written from Intel's manual: both must leave what the CPU leaves (bits the manual leaves
#            undefined and MXCSR's exception flags aside) and stop where it faults. Then, when wasi-sdk and node are
#            there, the same lifted C built as an app's is (wasm32, -O2) and run in Node from the same states,
#            against the same CPU (else one line says it is not run). Both must agree but for the forms in
#            tools/proofs/x86/known.txt (134 vector forms, each with its reason). 70 s. PROOFS_VECTORS (2,000)
#            states a form from PROOFS_SEED (0: the fixed set; the nightly gives the date). No prover (`tests/run.sh
#            proofs` proves the integer forms). Skipped without x86-64 with AVX2, GNU as, ld and objcopy, clang, or
#            the built lifter
#   insn32   tools/proofs/x86/native32.sh: 2,110 forms of 32-bit code (tools/proofs/x86/gen32.py: rcl and rcr,
#            the #DE cases of div and idiv, loop and jecxz among them; 416 on memory: addressing modes, the integer
#            groups on memory, push, pop, pushad, enter, leave, call and ret, the string instructions with DF both
#            ways, xchg, xadd, cmpxchg and lock; 267 x87: loads, stores, arithmetic, compares, the transcendentals,
#            the environment, at control words 0x27F, 0x07F and 0xE7F; 8 of the flags' upper half, DF and NT
#            through popfw and popfd, and of a segment register read) assembled once, lifted as a Windows program
#            (PE32) and as a DOS program (LE), and run on this machine's CPU in 32-bit mode from 2,000 states each
#            (registers, the x87 and a 4 KiB memory window at the same address everywhere: tools/proofs/x86/run32.h),
#            against both lifted C files with the real rt/cpu.h and against x86spec.h and x87spec.h. The DOS one's
#            divide error is run twice: as a stop, and resuming after the instruction (dos_divide_error). Then, when
#            wasi-sdk and node are there, each program's lifted C built as a 32-bit app's is (wasm32, -O2) and run in
#            Node from the same states, against the same CPU. Both must agree but for tools/proofs/x86/known32.txt
#            (59 x87 forms by name: RC ignored, NaN payloads, 80 and 64-bit values through a double, fscale, the
#            transcendentals; and two classes in any form, told by the value: double rounding at 24 bits, the
#            exponent's range). PROOFS_VECTORS and PROOFS_SEED (as insn) run others.
#            3 to 4.5 minutes, 175 s of CPU. Skipped without x86-64 and a kernel that runs 32-bit code, clang and
#            lld-link, objcopy, or the built lifter
#   insnseq  tools/proofs/x86/seq.sh: 202 functions of random sequences of insn's forms (tools/proofs/x86/seq.py: 200
#            from seed 1, and the fixed cases), with if/else diamonds, counted loops (some past 256 rounds, where a
#            loop that counts its rounds enters its function again) and conditions read far from their flags,
#            assembled, lifted five ways (the defaults, LIFTER_AGAIN=0, LIFTER_LOCAL_REGS=1 and =all, with and
#            without AGAIN; the same C is built once), and run on this machine's CPU from 100 states each against
#            the lifted C built for this machine and as wasm in Node. Compared: every register, XMM and YMM, MXCSR
#            but its exception flags, and the flags at the end but those the manual leaves undefined there (a flow
#            analysis of each function). PROOFS_SEQ_SEED, PROOFS_SEQ_COUNT, PROOFS_SEQ_STATES run others. 36 s.
#            Skipped as insn is
#   insnseq32 tools/proofs/x86/seq32.sh: the same for 32-bit code, with the x87 the games compute with. 154
#            functions (tools/proofs/x86/seq32.py: 150 from seed 1, and the fixed cases, one of them rounding down and
#            up) of insn32's integer forms and x87 code shaped like the games' hot code: loads of floats, doubles and
#            integers, dot products, compares read through fnstsw ax and test ah or sahf, fcomi, fcmov, _ftol and
#            _ftol2, the control word set to truncate around a loop, ffree in place of pops; with diamonds and counted
#            loops (some past 256 rounds, the flags read at their top summed in memory). Assembled as a PE32 and as an
#            LE, lifted with the defaults, LIFTER_AGAIN=0 and (the PE32) LIFTER_PART_BYTES=256, and run on this
#            machine's CPU in 32-bit mode from 60 states each against the lifted C built for this machine and as wasm.
#            Compared: the registers, the flags at the end but those undefined there, an 8 KiB memory window, the
#            x87's control word, its status word (TOP, and C0 to C3 where a compare defined them) and each register
#            that holds a value, bit for bit. seq32.py's analysis keeps every x87 value a double in range and every
#            rounding at 24 bits a single one, so known32.txt's x87 classes cannot occur. Then known32seq.txt's cases,
#            each of which must still differ. PROOFS_SEQ_SEED, PROOFS_SEQ_COUNT, PROOFS_SEQ_STATES run others. 50 s.
#            Skipped as insn32 is
#   cost     tools/perf/cost.py: the cost table, a tripwire for the lifted code's speed (docs/speed.md#the-speed-gate):
#            insn's 2,931 forms (at -O2) and insn32's 2,110 (as a Windows program, at -O1 and -O2) lifted and compiled
#            with an app's flags; each form's count of wasm instructions and the hash of its opcodes must be its line
#            in tools/perf/cost64.txt and cost32.txt (COST_RECORD=1 records them again). A minute. Skipped when the
#            clang is not packaging/toolchain.lock's wasi-sdk, or without GNU as, ld and nm, clang and lld-link, or
#            the built lifter
#   rv64insn tools/proofs/rv64/check.sh: the RV64 front end's 450 forms (tools/proofs/rv64/gen.py: integer,
#            compressed, loads, stores, atomics, F and D) assembled by llvm-mc, lifted by `lifter --rv64-one`, and run
#            in Unicorn (QEMU's RISC-V core) from 2,000 states each, against the lifted C with the real
#            rt/linux-rv64/rv64.h (on this machine, and as wasm in Node when wasi-sdk is there) and against rvspec.h,
#            written from the RISC-V manual: both must leave what Unicorn leaves, but for the forms in
#            tools/proofs/rv64/known.txt (none). Before that rounding.c: rv64.h's rounding modes other than to
#            nearest against this machine's. 40 s. Skipped without llvm-mc, clang, the built lifter, or Unicorn's C
#            library (pip install unicorn==2.1.4; PROOFS_PYTHON names the python3 it is in)
#   a64insn  tools/proofs/a64/check.sh: 1,403 AArch64 integer, load, store and system forms (tools/proofs/a64/gen.py)
#            assembled (llvm-mc), lifted one word at a time (`lifter --a64-one`), and run in Unicorn (QEMU's AArch64
#            core: this step's CPU) from 2,000 states each, against the lifted C with the real rt/linux-a64/a64.h and
#            against a64spec.h, written from the Arm ARM; then 1,507 floating-point, vector and SIMD&FP load and
#            store forms (fpgen.py) the same way, against a64fspec.h for the scalar floating point, and their lifted
#            C again as wasm (wasi-sdk, Node); the integer forms' C linked as wasm (intlink.c). About 4 minutes. No
#            prover (`tools/proofs/run.sh a64` proves the integer forms). Built with UBSan's checks (ubcheck.h); fails
#            on a form whose lifted C differs, is not lifted, is compared with nothing or has undefined behaviour in C,
#            unless tools/proofs/a64/known.txt lists it with that kind. Skipped without llvm-mc, clang, the built
#            lifter, or a python3 that imports unicorn (PROOFS_PYTHON)
#   a64svc   tests/a64svc/run.sh: rt/linux-a64/sys.c's svc #0x80 against xnu's platform call (codes 2 and 3 set and
#            read the thread pointer TPIDRRO_EL0, other codes change nothing, other calls stop the program), built with
#            this machine's clang; the cases that differ are tests/a64svc/known.txt's. a2c-rt.c's copy has the same lines
#   a64bench tests/a64bench/run.sh: fixtures/a64bench (seven workloads, among them Objective-C-shaped message sends
#            and C++-shaped virtual calls) built for aarch64 Linux, lifted, compiled for this machine and run; each
#            checksum must be the host's, also lifted with LIFTER_A64_LOCALS=1. Then, with Unicorn, tools/aotjit/run.sh: a JIT's profile, the mix of JIT
#            and lifted code, the lift with the call targets the JIT saw; the same checksums. About 40 s, 5 without
#            Unicorn. Skipped without clang's AArch64 target or ld.lld. Their times in wasm: tools/perf/a64/ab.sh
#   a64calls tests/a64calls/run.sh: a function that makes 2,000 calls, lifted without options: its checksums the host's,
#            each call's check returns from the chunk when the call comes back elsewhere (not a jump to its dispatch
#            switch), its chunk compiled for wasm32 within a minute; with capstone for python3, tools/multiisa/a2c/a2c.py
#            writes the lifter's C for it and for fixtures/a64bench. About 20 s. Skipped without clang's AArch64 and
#            wasm32 targets or ld.lld
#   a64hle   tests/a64hle/run.sh: fixtures/a64copy (copies and fills through ldp/stp loops of q registers) lifted as
#            it is and with LIFTER_A64_HLE (its two routines done by the host as memcpy and memset), compiled for this
#            machine; both checksums must be the host's. About 1 s. Skipped like a64bench
#   a64flags tests/a64flags/run.sh: fixtures/a64flags (a compare whose flags fall through into another function's
#            code) and fixtures/a64bench lifted with LIFTER_A64_FLAGS=abi (the flags in each chunk's locals) and
#            compiled for this machine; the results must be the fixture's and the host's. About 3 s. Skipped like a64bench
#   a64fma   tests/a64fma/run.sh: rt/linux-a64/a64.h's FMLA and FMADD (one rounding, Arm's NaNs) built for wasm
#            against the same built for this machine, on 2 million cases; again built with relaxed SIMD
#            (-DA64_WASM_RELAXED_FMA), single and double precision, when this Node's relaxed multiply-add is fused
#            and this clang has it (16 or later). About 2 s. Skipped without clang's wasm32 target, wasm-ld or node
#   a64xregs tests/a64xregs/run.sh: LIFTER_A64_XREGS=scalar (x0-x30 as 32 globals, not the array X): fixtures/a64xregs
#            (svc #0x80 between register writes and reads), fixtures/a64copy with the host's memcpy and memset, and
#            fixtures/a64bench, with the flags local too, compiled for this machine; then the JIT's mix where Unicorn
#            is. The results must be the fixture's and the host's. About 25 s. Skipped like a64bench
#   a64ic    tests/a64ic/run.sh: the lifter's inline caches (LIFTER_A64_IC): fixtures/a64ic (a copy that branches on
#            fcmp's flags; copies that write memory atomically or a SIMD register, then miss) with and without them,
#            compiled for this machine, must give the fixture's results; then, with clang's wasm32 target, wasm-ld and
#            node, a frame of 512 call sites must give C's checksum and run in under 0.6 of the lift without them. About
#            15 s. Skipped without clang's AArch64 target, ld.lld, llvm-nm or llvm-objdump
#   a64a2w   tests/a64a2w/run.sh: tools/aotjit/a2w.py (a simple AArch64-to-wasm translator, the JIT tools/aotjit/vsjit.sh
#            measures pisco against) on fixtures/a64bench, its registers in locals and in memory: the integer
#            workloads' checksums in Node must be the straight C's. About 8 s. Skipped without clang's AArch64 and
#            wasm32 targets, ld.lld, wasm-ld, node or python3's capstone
#   a64hyb   tests/a64hyb/run.sh: tools/aotjit/hybrid.sh's mix of a2w.py's code and pisco's lifted code in one wasm
#            process, with four sets of hot chunks (the send, some methods, the loops, nearly all): fib's, objc's and
#            virt's checksums must be the JIT's and the lifted code's. About 25 s. Skipped as a64a2w is, or without
#            llvm-nm
#   a64live  tests/a64live/run.sh: tools/aotjit/live.sh tiers fib, objc and virt up from a2w.py's JIT to pisco's lifted
#            code while each runs, in one wasm process, on the JIT's own profile: the checksums must stay the same and
#            the tiered functions must leave the JIT; and fixtures/a64mega's call site with 64 targets, of which the
#            JIT's profile must keep at least 40; and its frame-sized sends, lifted in the background while 200 frames
#            go on; and fixtures/a64interp's bytecode interpreter (a switch's jump table). Its limits on a lift's
#            time are in this machine's time to compile a function of 2,000 calls. About 2.5 min. Skipped as a64a2w
#            is, or where clang has no [[clang::noinline]] on a statement or wasm-ld no --table-base
#   calls    fixtures/calls (llvm-mingw, 64-bit and 32-bit): 3,000 functions called by address from four threads, each
#            the right one (the runtime's table of the targets found last, rt/rt.h), then a wrong pointer of each kind,
#            which must end the app with the address it called
#   memgrow  fixtures/memgrow (at 64 and 32 bits): eight threads take 4,000 blocks of the C heap; then four take 4,800
#            blocks while four take 1,600 regions: no piece lies on another, every byte written is still there. Then
#            regions of a few pages and larger ones over the same places, each zero to its last byte, and
#            3,000 small regions, half of them let go and taken again: zero, side by side, in the places let go. Three
#            runs each, and three at wasm64 where its C library is (docs/memory.md)
#            Then fixtures/memgrow/note.c: a thread that is held while others add more memory than the reserve
#   win32    the 32-bit apps in Node: hello, and the x87 and crt32 apps against what they printed under Wine
#            (fixtures/*/expected.txt; tools/oracle-wine/oracle.sh run makes them again); the exe with its DLL and
#            fixtures/cxx as 32-bit llvm-mingw programs, C++ exceptions through their DWARF unwinder included; and
#            fixtures/switch32: forms of a switch whose table's length only the code tells
#   win32api fixtures/win32api, a 32-bit program (llvm-mingw) that calls the Windows functions BioShock Remastered's
#            start needed (docs/bioshock.md): the version of Windows, lstr*, atoms, names and folders, the wide window
#            functions, a bitmap from a DIB, XInput 1.3 by ordinal, DirectInput's Unicode interface, the UCRT's
#            start-up tables with 4-byte entries, GOG Galaxy's SDK with no client. What it prints in Node, strict,
#            must be fixtures/win32api/expected.txt (Windows' documented answers, checked by hand; the path, version
#            resource and heap lines also as Wine prints them, but for "C:" alone, to which Wine adds a separator and
#            Windows does not: .github/workflows/answers-windows.yml), and built with a recipe whose registry says Windows 7
#            SP1 its version lines must say 6.1.7601.
#            And high.exe, linked at 0x10900000 as BioShock Remastered's exe is: its regions and heap blocks must lie
#            in the 257 MiB below the image as well as above it, none on it (fixtures/win32api/expected-high.txt)
#            And sdl.exe, what SDL 2 and POSTAL call: it must print what it prints under Wine (expected-sdl.txt)
#   win32sdl fixtures/win32sdl, a 32-bit program (llvm-mingw) that calls what SDL 2 asks of Windows before the first
#            frame (docs/shadow-warrior.md): display modes, cursors and icons from bits, a window's class and title,
#            .ini files, a UUID as text, the C runtime's descriptors and searches, the maths Visual C++ calls with SSE2
#            registers, a window with OpenGL that changes its size; and what SteamWorld Dig's libraries ask: regions, a class
#            in the narrow form, a message posted to a thread, a named pipe. What it prints in Node, strict, must be
#            fixtures/win32sdl/expected.txt (Windows' documented answers, checked by hand, but for the named pipe, which
#            the runtime does not make; the lines that do not depend on the PC are compared with Windows' own:
#            .github/workflows/answers-windows.yml)
#   desktop32  fixtures/desktop32, a 32-bit program (llvm-mingw) that asks what SDL 2 asks of the desktop before its
#            first frame (docs/vvvvvv.md): the monitor, the keyboard's layout, the screen's pixel format, a wait for
#            messages, notices of devices, HID and SetupAPI with no device, XInput 1.3 with no pad, DirectInput through
#            COM; and what SDL's message box and Microsoft's HLSL compiler ask (docs/super-hexagon.md): a text's extent,
#            DrawText, a layered window, msvcrt.dll's _s functions and _ftol2. What it prints in Node, strict, must be fixtures/desktop32/expected.txt: Wine's lines but for two
#            answers Microsoft documents (the program's header names them). Then tests/gfx/desktop32-pad.sh, with Chrome:
#            a gamepad that comes and goes while the program runs, told with WM_DEVICECHANGE and read through XInput 1.3
#   win64api fixtures/win64api, a 64-bit program (llvm-mingw) that calls the Windows functions Rise of the Tomb
#            Raider's start needed (docs/rise-of-the-tomb-raider.md): the version of Windows wherever it is told
#            (GetVersionEx, GetVersion, RtlGetVersion, the PEB, VerifyVersionInfo in both forms, and the registry values the base
#            gives an image), random bytes (RtlGenRandom, CryptGenRandom: written, and other ones each time), a named
#            pipe's server end with no client and the security descriptors it is made with, what else the game's start
#            asks of the system (heap settings, the user's nation, the system's folder, module names, folders made
#            with their parents, file locks, the registry's dispositions, the debugger's search path), what it asks of
#            its window and the devices (a window's placement, rectangles, an icon, the cursor, a raw input device's
#            name, the timer's periods), the screen as DXGI's output and as user32's monitor (one handle), its own
#            version resource read through version.dll, and NtWriteFile at a ByteOffset (there, at the file's
#            position, at its end). The Network List Manager, which says "not connected" and
#            whose other methods stop a strict run by their names, and a class COM does not know, said once in the log
#            and counted with SW_TRACE. Then what a program with libuv in it or an older one asks for: MulDiv, letters
#            made small or large (CharLowerW, CharUpperW and their Buff forms), the
#            system's folders by their ANSI names, a file's times, the user's folders that are there before they are
#            asked for, a DLL's name that ends in another's, the ntdll calls libuv looks up, sockets that are not
#            connected, WinHTTP's proxy settings, a shader's input signature. And files by their names: the current
#            folder moved and the names that start there, GetFullPathName, the W forms with a letter beyond ASCII, a
#            file copied or renamed onto itself, a handle that only appends, a folder renamed with its file, a file
#            outside the program's folder deleted or renamed by its handle. What it prints in Node, strict, must be
#            fixtures/win64api/expected.txt (Windows' documented answers, checked by hand; not run under Wine). The last
#            part's lines are compared with Windows' own (.github/workflows/answers-windows.yml)
#   unreal64 fixtures/unreal64, a 64-bit program (llvm-mingw) that calls what an Unreal Engine 5 program asks of Windows up
#            to its first frame, in four runs: `crt` (the C runtime's numbers from UTF-16 text, the zone's data, errno's texts,
#            signals, aligned blocks, file numbers), `system` (GetProcAddress by number, xinput1_4 with no controller, the
#            process, .ini files, a file's full name, languages, the program's resources, the registry's values in turn),
#            `network` (BCryptGenRandom, sockets' events, no adapter, empty certificate stores) and `window` (the window's
#            data, the clipboard, GDI's bitmaps and regions, the window manager's refresh). Strict, on the host's clock, on
#            the virtual one and in a zone with summer time, each must print fixtures/unreal64/expected-<part>.txt (what Windows documents, checked by
#            hand; not run on Windows or under Wine)
#   vfs      tests/vfs/run.sh: rt/vfs.c, the Windows runtimes' file system, by itself (wasm32, as a 32-bit app has it;
#            Node, a host of the test's own): what a program of fixtures/ cannot set up. An app from an image whose
#            exe is in a folder below C:\: wherever the current folder is moved, a name opens what its full name
#            opens. Files with no block of memory for their bytes (a file of the folder, a kept file, one of 4 GiB):
#            not opened for writing, error 8, and the host is never asked to copy to no block. A file written a MiB
#            at a time until there is no room, and a write refused at an offset. Files written and deleted under new
#            names. What the host is told to keep and to forget when a file is renamed onto itself and a folder is
#            renamed with its files; a folder with a file open below it, and a drive's root, stay as they are.
#            Must print tests/vfs/expected.txt
#   win64    the 64-bit crt64 app in Node against what it printed under Wine (fixtures/crt64/expected.txt): msvcrt.dll's
#            printf family with its arguments in the call, more than four and doubles among them, its qsort, and
#            _fstat64 and _fstat64i32 of a file and of descriptors that are not open
#   win64libs fixtures/win64libs, 64-bit programs (llvm-mingw) that call a library of base/windows-x64 their recipe
#            asks for: galaxy.exe, GOG Galaxy's SDK (Galaxy64.dll) as GOG's Steam API wrapper calls it, with no client:
#            nobody signed in, a sign-in that fails to each listener once, the unauthorized error on its thread. What
#            it prints in Node, strict, must be fixtures/win64libs/galaxy.txt (the SDK's documented answers, checked by
#            hand), and with the argument `unanswered` a method nothing answers must stop the run with its name.
#            And tobii.exe, Tobii's Stream Engine as the game's exe calls it, with no eye tracker: it starts, finds
#            none, and stops, and its Game Integration API gives no object (fixtures/win64libs/tobii.txt); with
#            `unanswered`, a device's context stops the run. xess.exe, Intel's XeSS on a device it does not support, and
#            geforce.exe, GeForce Experience's SDK on a PC without that program, in the same way.
#            galaxy_sdk.exe loads Galaxy64.dll by its path, as a wrapper over several stores does: the interfaces are those
#            of the version in that file's resource (or in the one beside the exe), SDK 1.150's and 1.152.10's (galaxy_sdk.txt), and 1.151 stops the run
#   ucrt     fixtures/ucrt, a 64-bit program (llvm-mingw) that calls the Universal C runtime's API sets: the wide file
#            functions, fgetwc / fputwc, _Getdays, _Gettnames, _Strftime, _Wcsftime and their kin; what it prints in
#            Node, strict, must be what it prints under Wine (fixtures/ucrt/expected.txt). And start.c, what Rise of
#            the Tomb Raider's start needed: descriptors that share a file (_dup2), stderr reopened (freopen),
#            _sprintf_p, _strlwr, swscanf, _beginthread, _access, _rmdir of a folder that holds a file, wcstok_s, _mbspbrk, _wcsnicmp, _wcsupr, _fdtest, _fdsign, strtold, set_terminate and terminate; its lines must be
#            fixtures/ucrt/start.txt (the documentation's answers, checked by hand; not run under Wine). And
#            text.c, text-mode streams in both widths, against Wine (fixtures/ucrt/expected-text.txt)
#   dos      small LE programs in Node: a jump and fall-through into a separate lifted entry preserve the flags; a
#            program that writes over its own code (a count, a ModRM byte, a field through a register) runs what it
#            wrote, jumps to evenly spaced cases, keeps the interrupt flag through popfd, has a stack with a base and
#            calls a copy it made of a routine; four that make an instruction that was not lifted stop there
#   dos16    tests/dos16.sh: a 16-bit real-mode program of our own in Node: dropped return addresses, an operand and a
#            routine it writes as it runs, the clock's interrupt, the retrace, expanded memory, the recipe's environment
#   atari2600  tests/atari2600.sh: an Atari 2600 cartridge of our own (8 KB, E0 bank switching), made by the test,
#            lifted and run in Node: its RAM holds the values its code works out (decimal arithmetic, a table of
#            return addresses, an indirect indexed load, PHP's flags, a switched slice)
#   atari800xl  tests/atari800xl.sh: an Atari 800XL cartridge of our own (16 KB), made by the test, lifted and run in
#            Node: the runtime starts it as the OS would, and its RAM holds the values its code works out
#   linux    fixtures/linux-hello, a Linux x86-64 program statically linked with musl (tools/setup-toolchain.sh musl;
#            skipped without it): what it prints of its C library must be what it prints when run here, on Linux,
#            and what it prints of the machine must be the machine rt/linux-x64/ describes (expected.txt). Then
#            fixtures/linux-proc (fork, pipes, execve, a script, wait4, a longjmp across a fork, a fork with 40,000 blocks
#            allocated; no process given more than the 64 MiB it starts with and its stack's 8) must print what it
#            prints run here. Then fixtures/linux-files, as an image: two names that differ by case, links, a script
#            without its executable bit, as on this machine
#   neofetch neofetch (docs/neofetch.md), when tools/build-neofetch.sh has built its root into out/neofetch: its image
#            built by `pisco build`, run by `pisco run` in strict mode on the virtual clock, its output as for a pipe;
#            it must print recipes/neofetch/traces/pipe.txt (NEOFETCH_RECORD=1 records it again), and the same in
#            headless Chrome
#   expocounter  the Expo counter, a React Native app (docs/react-native.md), when tools/build-expo-counter.sh has
#            exported it into out/expo-counter/root and Hermes is built (tools/setup-toolchain.sh hermes): its image
#            built by `pisco build` (its config the spec's), run by `pisco run` in Node and its button tapped twice:
#            three frames, the count 0, 1 and 2, each the picture recorded in recipes/expo-counter/traces/frames.txt
#            (EXPO_RECORD=1 records them again); then in headless Chrome, clicked twice: its third frame, and its end
#   dotnet   tests/dotnet.sh fixture: the .NET Framework runtime (docs/dotnet.md), when the .NET SDK's compiler is there
#            (tools/setup-toolchain.sh dotnet): the generated table of natives is its sources', the
#            shader translator alone gives WGSL that Chrome compiles, or refuses (tests/dotnet-glsl.c), then our own program,
#            fixtures/dotnet-hello, compiled for .NET Framework 4, built by `pisco build` and run in Node and headless
#            Chrome: its checks (files, XML, hashes, numbers, delegates, SDL2, OpenGL) are ok, what it wrote is
#            what is kept, its 30 frames in Chrome are the picture first recorded, and a swap interval waits for the
#            refreshes a display counts
#   hammerwatch  tests/dotnet.sh game: Hammerwatch from its recipe (docs/hammerwatch.md), when the user's copy is there
#            (HAMMERWATCH_DIR, default the one Steam installed): its session in Node, from the first start through the
#            menus and the first floor of the castle to the pause menu, on the virtual clock: 1,046 frames, the draws
#            at its 8 checkpoints those of recipes/hammerwatch/traces/first-floor.txt (HAMMERWATCH_RECORD=1 records
#            them again). About a minute
#   fastfetch  fastfetch as a Linux app (docs/fastfetch.md), when tools/build-fastfetch.sh has built it into
#            out/fastfetch: lifted, run in Node in strict mode on the virtual clock with its logo left out and its
#            output as for a pipe; what it prints must be recipes/fastfetch/traces/pipe.txt (FASTFETCH_RECORD=1
#            records it again). Then its image, built by `pisco build` and run by `pisco run`, must print the same
#   x64      tests/x64.sh: our x86-64 test programs (linux-hello, linux-proc, avx one check at a time, bench and the
#            reductions in tools/x64/repro) on the fork of unkernel with an x86-64 front end, against their native runs
#            (docs/research/x86-paths.md); tools/x64/setup.sh fetches it (KERNEL=: another build, ours from
#            tools/x64/build-kernel.sh); not a default step
#   avx      tests/avx.sh: fixtures/avx (AVX, AVX2, FMA and BMI, built for Zen 2 with musl) and fixtures/sse41 (the x87's sines too) lifted, their results against
#            what it printed on the CPU (fixtures/avx/expected.txt); skipped without musl
#   cowsay   cowsay on perl (docs/cowsay.md), when tools/build-cowsay.sh has built its root into out/cowsay: its image
#            built by `pisco build`, run by `pisco run` in strict mode with several cows and options; each must print
#            what the same root's perl prints here (the oracle), and the first the same in headless Chrome
#   saves    tests/saves.sh: an app's saves in its state file: fixtures/saves (llvm-mingw) counts its runs in S:\ and in
#            its own folder, with SW_SAVES and then with SW_STATE. Off means off: without SW_STATE, Node loads none of
#            the state code (web/state-node.mjs, state.mjs; tests/loaded.mjs sees every module loaded), with it it does
#   changelog  tools/changelog.mjs: every entry in changelog/ (the changelog on GitHub Pages) is well formed
#   proofs   (not in the default) tools/proofs/run.sh: the proof of concept of docs/research/formal-verification.md.
#            1,525 instruction forms, assembled and lifted, proved by CBMC to leave every register and flag as Intel's
#            manual says (tools/proofs/x86: the forms known to fail are listed there, and the step fails when the list
#            changes); the RV64 and AArch64 front ends' integer forms against their manuals the same way
#            (tools/proofs/rv64, tools/proofs/a64); the same facts in Lean and in Rocq; the GPU ring's model checked by
#            TLC. 85 minutes the first time; then a CBMC run whose C and options are unchanged is not run again
#            (tools/proofs/cache.py, ~/.cache/pisco-proofs). A leg
#            whose prover is not in ~/tools/proofs is skipped (tools/proofs/setup.sh)
#   perf     (not in the default) tools/perf/ab.sh: the lifted code's speed, this checkout against PERF_REF (default:
#            the commit where HEAD left origin/main; `baseline`: tools/perf/baseline's), each side built by its own
#            pisco and lifter (the base in a git worktree, out/perf/base): fixtures/perf32 (x87, at -O1), fixtures/bench
#            (at -O2), Narbacular Drop's menu-to-level and Tag's level2-paint sessions (ms a frame in windows of them;
#            their installers fetched by pisco build --yes; a game whose download fails is skipped). PERF_WHAT: some of
#            perf32 bench nd tag. Each round runs base, head and base again (PERF_PAIRS, 7), the least time of each
#            kept; fails when head is slower by more than 3 % (PERF_LIMIT; 10 with CI) or twice the base-against-base
#            noise, or when a game's checkpoints are not its trace's or the fixtures' checksums differ. Tag's build is
#            about 11 minutes a side the first time (docs/speed.md#the-speed-gate)
#   spirv    tests/spirv.mjs: web/gpu/spirv-prep.js's rewrite on SPIR-V modules written word by word (a write of
#            gl_PointSize removed, the other members of gl_PerVertex kept; a table of constants made a constant of
#            the module, and what is none left alone; a struct whose first member is past offset 0, as vkQuake's fog
#            constants: the byte each read ends at, by WGSL's layout and in the WGSL naga writes); what differs is in
#            tests/spirv-known.txt
#   spirvinline  tests/spirv-inline.mjs: functions given a ray query put in place of their calls (web/gpu/spirv-inline.js), as wgpu
#            writes them: a module run by a small interpreter before and after; with naga, such a shader's WGSL is valid. A second
#   copied   tests/copied.mjs: the bytes of a GPU's buffer known from the copies into it (web/gpu/copied.js), against a model of the
#            buffer; and which bytes owed to the app a query waits for (web/gpu/counts.js). A second
#   dxil-wasm  tests/dxil-wasm.mjs: the page's translators of Direct3D 12 shaders, against the native host's (skipped where web/dxil is not built)
#   dxil     tests/dxil.mjs: web/gpu/dxil-prep.js's rewrite of what dxil-spirv makes of a DXIL shader (16-bit halves, a
#            wave's counts, a discard in the middle of a block, the question for a NaN), on small modules; the WGSL is read by naga
#   shadow   tests/shadow.mjs: web/gpu/shadow.js, the copies of large mapped Vulkan buffers and their compare with guest
#            memory (wasm SIMD, and the JS loop it falls back to), with 32- and 64-bit memories; skipped without wasm
#            multi-memory and Memory64 (Node 24 has both)
#   sent     tests/sent.mjs: web/gpu/sent.js, what a GPU back end sends of buffers in guest memory: a reported buffer
#            once and then what reports name, by blocks, a buffer not reported each time; held bytes never sent over;
#            the account by kind and frame; SW_GPU_VERIFY says a write with no report, and not one reported late; and
#            web/gpu/addresses.js, which buffer an address is in
#   explicit tests/explicit.mjs: web/gpu/explicit.js on a stand-in for a GPU: a texture written and drawn several times
#            in a frame (each draw sees its write; whole writes in one submission), bind groups and storage that go with
#            their textures
#   viewformats  tests/view-formats.mjs: web/gpu/view-formats.js, the formats of the views bound that a pipeline is made
#            for, kept from draw to draw: 40,000 draws, between them views, tables, root signatures and resources changed,
#            destroyed and made again with a used id, each answer as worked out from nothing; and what is worked out,
#            counted: nothing for a draw whose views are the last one's
#   refresh  tests/refresh.mjs: web/gpu/refresh.js, the display's refreshes a waiting present counts, at 50 to 240 Hz; and
#            each vertex format Vulkan offers has its WebGPU one (web/gpu/vertex-formats.js)
#   answer-blocks  tests/answer-blocks.mjs: what the GPU gave back, copied into memory that is used again
#   uploads  tests/uploads.mjs: web/gpu/uploads.js, buffers' bytes through mapped buffers in place of writeBuffer, on a
#            stand-in for WebGPU's queue: 3,000 segments of writes over each other, each buffer as writeBuffer alone gives it;
#            the same by the native host's queue; a segment in pieces (web/gpu/pieces.js); render targets a shader may write
#            (web/gpu/storage.js); sets of descriptors found again (web/gpu/descs.js); translations kept (web/gpu/shader-store.mjs)
#   badgroup  tests/bad-group.mjs: bind groups WebGPU refuses (web/gpu/group-check.js), on a stand-in for its device: named
#              once, the draws with one told from the others
#   pipelines  tests/pipelines.mjs: web/gpu/pipelines.js without a GPU: the policies for a draw whose pipeline is not
#            made (wait, skip, a budget a frame), a frame's budget, the pipelines' record (written, read back, added
#            up, most used first), the warm-up's order (those met first first), concurrency and counters, the null back
#            end's count (a resource destroyed forgotten); and
#            web/gpu/layouts.js: whose pipelines get a layout of our own, its entries, when WebGPU's own is taken
#   explicitdraws tests/explicit-draws.mjs: the page's reader of explicit records (web/gpu/explicit.js: Direct3D 9's and
#            OpenGL's draws) over a device of our own that only counts: a strip's pipeline has the width of its
#            indices; a pipeline its draw waits for is counted as asked for by a draw; the bind groups' table grows
#            until no draw of the scene misses it (two textures 64 ids apart, 300 textures), and after a texture is
#            destroyed each group is looked for once; an append to a buffer the frame's draws use keeps the buffer,
#            a discard makes a new one
#   folded   tests/folded.mjs: every record in docs/folded.md names its full text at a commit (found there when the
#            commit is in this clone), every link to a record finds one, and no Markdown link points to a missing page
#   chrome   hello, threads and cxx again in headless Chrome (WebGPU on SwiftShader), the 32-bit apps and linux-hello
#   web      tests/web.sh: images exported for a web server (tools/web-export.mjs) the same twice, run in headless
#            Chrome from the tree as from their folders, and the player embedded and driven through its states
#            (tests/player.mjs, docs/player.md); the images pulled into the store (skipped without)
#   storetab tests/storetab.sh: the store's build in a tab end to end in headless Chrome (building-in-the-page.md):
#            over a site made here (the builder's bundle for hello32 with the pages, and the catalogue with hello32 as
#            an app built in the tab), the store's pages from cloud/'s development server: the file dropped on /check,
#            built, listed in /library, played from OPFS, its 7 checks passing. About 2 minutes. Skipped without
#            cloud/node_modules (pnpm install in cloud/) or Chrome
#   opfsplay tests/opfsplay.mjs: hello32 and Doom copied into this origin's OPFS from a page of the same origin, then
#            played by the player from there (?app=<n>&from=opfs) in headless Chrome with the server holding none of
#            their files: hello32's 7 checks pass, Doom draws its first picture. The images from the store, else pulled
#            (target/release/pisco pull) into out/opfsplay/home
#   montezuma800xl  tests/gfx/montezuma800xl.sh: Montezuma's Revenge on the Atari 800XL, when its cartridge is there
#            (MONTEZUMA_800XL_ROM): its recipe built by pisco build, its session played by pisco run to its end; with
#            atari800 (tools/setup-toolchain.sh atari800) how many of its pictures are the oracle's (measured)
#   montezuma2600  Montezuma's Revenge on the Atari 2600 (docs/montezumas-revenge.md), when its ROM is there
#            (MONTEZUMA_2600_ROM, default ~/games/montezuma_revenge.bin; ale-py's wheel has it) and Stella is
#            (tools/setup-toolchain.sh stella): lifted with base/atari-2600 and run in Node on the virtual clock, its
#            RAM (all 128 bytes) and its picture (160 x 210) must be Stella's at every frame, with no input for 500
#            frames and through two games played from seeds (tools/oracle-stella/oracle.py) to their end or 1,500 frames;
#            then the recipe built by pisco build and its session (sessions/first-room.json) played by pisco run, the
#            same checks against Stella playing the same steps
#   stockfish  Stockfish 19 from its recipe (recipes/stockfish), when its release zip is there (SF_ZIP, default
#            ~/untrusted/stockfish19/stockfish-windows-x86-64-universal.zip): built by pisco build, its config the spec's,
#            and its bench run by pisco run must search 2,497,913 nodes, the number the release publishes (minutes)
#   ps5raymarch  the PS5 raymarching tech demo from its recipe (recipes/ps5-raymarch), when its v1.4 zip is there
#            (PS5_ZIP, default out/ps5-raymarch/raymarch-techdemo-1.4.zip, where tools/build-ps5-raymarch.sh keeps it):
#            built by pisco build, its config the spec's, and its smoke test (180 frames, 3 scenes) run by pisco run
#   daggerfall  Daggerfall from its recipe (recipes/daggerfall), when Steam's DAGGER folder is there (DAGGER, default
#            ~/games/daggerfall/DAGGER) and its FALL.EXE is Steam's 1.07.213: built by pisco build, its config the
#            spec's, and 900 frames (its logos and intro) run by pisco run on the virtual clock without a fault
#   arena    The Elder Scrolls: Arena from its recipe (recipes/arena), when Steam's ARENA folder is there (ARENA, default
#            ~/games/arena/ARENA) and its ACD.EXE is Steam's 1.07: built by pisco build, its config the spec's, and the
#            session first-dungeon (a new game, the first cell, its gate, a fight) played twice, strict, on the virtual
#            clock: every checkpoint, music notes, and two logs that are the same
#   nam      NAM from its recipe (recipes/nam), when Steam's NAM folder is there (NAM, default ~/games/nam/NAM): built
#            by pisco build, its config the spec's, and its session (the intro, a new game, the first level: walking,
#            firing, the mouse, saving, loading, quitting) played twice by pisco run on the virtual clock: the program
#            ends with code 0, its checkpoints at the frames recorded in recipes/nam/traces/base-camp.txt, both logs the same
#   postal   POSTAL from its recipe (recipes/postal), when Steam's folder of the game is there (POSTAL, default
#            ~/games/postal): its program built by tools/build-postal.sh, the image by pisco build, its config the
#            spec's, and its three sessions run by pisco run, strict, in Node: each checkpoint at its frame
#            (recipes/postal/traces/), a game saved, the settings written and the program ended (minutes the first time)
#   duke     Duke Nukem 3D: Atomic Edition from its recipe (recipes/duke-nukem-3d), when Megaton's classic folder is there
#            (DUKE, default ~/games/duke/gameroot/classic) and its DUKE3D.EXE is Megaton's 1.5: built by pisco build, its
#            config the spec's, and its session (a new game, a save, a load) played to its end by pisco run
#   nd       Narbacular Drop, when the installed game is there (ND: its folder; default: the oracle's prefix):
#            built with its recipe and run in strict mode. Its calls until it asks for Direct3D 9 must be the
#            ones it makes under Wine (recipes/narbacular-drop/traces/start.txt). Then the menu-to-level session
#            on the virtual clock with the null Direct3D 9 device: it must end with exit code 0 after every
#            checkpoint, each at the frame and with the Direct3D calls recorded in traces/menu-to-level.txt,
#            and a second run must give the same log (ND_RECORD=1 records the checkpoints again). Its draws go
#            through the fixed-function shaders to the null GPU back end, which must find every record consistent;
#            the shaders it made must pass naga
#   ffp      tests/gfx/d3d9-ffp.sh: Direct3D 9's fixed-function pipeline as WGSL (rt/windows-x86/d3d9_ffp.c), built
#            natively: the shaders of a representative set of state keys, validated with naga
#   sm       tests/gfx/d3d9-sm.sh: Direct3D 9's shader translator (rt/windows-x86/d3d9_sm.c), built natively: shaders
#            assembled to cover shader models 1.1 to 3.0, each one's WGSL validated with naga (SM_CAPTURED: a folder of
#            an app's captured bytecode, translated too)
#   dxbc     tests/dxbc.sh: Direct3D 11's shader bytecode (shader models 4.0 to 5.0) to WGSL (tools/dxbc-wgsl): our HLSL
#            (fixtures/dxbc) compiled by the d3dcompiler_47.dll of ezEngine's release under Wine, and the release's
#            234 cached shaders, translated and validated by naga; then made into pipelines by Chrome's WebGPU, and
#            fixtures/dxbc/cs_ops.hlsl run there: its results must be Direct3D 11's under Wine (cs_ops.expected).
#            Skipped without the release's zip (EZ_ZIP, default ~/games/ezEngine.Release.26.9.0.zip)
#   dxbcdiff tests/dxbcdiff.sh: the DXBC translator against a reference interpreter of the bytecode (docs/spec/shaders.md):
#            fixtures/dxbc/diff.asm and 300 random shaders (DXBCDIFF_RANDOM) translated, validated by naga, run in
#            headless Chrome (SwiftShader) on random inputs, and every value compared with the reference's. Without
#            Chrome (CHROME), the translation and naga only
#   dxbcgame tests/dxbcgame.sh: the same with a game's own shaders (DXBC_GAME: files that hold DXBC containers, such as
#            BioShock Remastered's ShaderCache.pcs11), on the machine's GPU (DXBCDIFF_GPU=swiftshader for SwiftShader;
#            minutes to hours). Skipped without DXBC_GAME
#   d3dreflect  tests/d3dreflect.c: D3DReflect's reading of DXBC (rt/windows-x64/dxbc_reflect.h), built natively: a
#            container made by the test read back; with the release's zip (EZ_ZIP), its 234 cached shaders, whose
#            reflection as ezShaderCompilerHLSL kept it from Microsoft's D3DReflect must be what the same steps make
#            of ours, byte for byte
#   d3dx    fixtures/d3dx: Microsoft's D3DX (the user's own d3dx9_35.dll: D3DX_DLL, default ~/untrusted/tag/cab/) lifted
#            with a 32-bit program that preprocesses and compiles HLSL through it; what it prints must be what it prints
#            under Wine with the same DLL (fixtures/d3dx/expected.txt). Skipped without the DLL
#   gdi      rt/windows-x86/font.c (gdi32's fonts) built natively by tests/gdi/fonts.c, which asks it what
#            tools/oracle-wine/gdiprobe.c asks Wine's GDI; with the probe's answers (out/oracle/narbacular-drop/
#            gdiprobe.txt) every measurement D3DX and the game read must be Wine's (tools/oracle-wine/gdi-compare.py),
#            and the glyph pixels' differences are printed
#   ndgfx    tests/gfx/nd.sh: Narbacular Drop's session in headless Chrome, drawn (WebGPU on SwiftShader): a PNG at
#            every checkpoint, and the still screens close to the oracle's screenshots when those are there (minutes)
#   winchild tests/winchild.sh: a 32-bit Windows program starts another beside it and waits for it
#            (fixtures/win-child), in Node. Skipped without llvm-mingw
#   steam    tests/steam.sh: a game that asks Steam at its start (docs/spec/host.md#steam): fixtures/steam, whose image names
#            Steam's app 1, which is no game: no in Node and in pisco open's page (Chrome); its lines after a yes, from a
#            stand-in in a copy of the hosts; what only looks like a yes is a no; the local server's question. Skipped
#            without llvm-mingw
#   steam64  tests/steam64.sh: the same for the 64-bit library (fixtures/steam64, steam_api64.dll), in Node: its lines after a no
#            and after a stand-in's yes; a method or an interface nothing answers stops the run with its name,
#            without SW_STRICT too. Skipped without llvm-mingw
#   vc2010   tests/vc2010.sh: Microsoft's Visual C++ 2010 redistributable (VC2010) read by a cab step: its two DLLs, by
#            their sha256
#   galaxy   tests/galaxy.sh: a GOG Galaxy installer (BIOSHOCK_SETUP: BioShock Remastered's, its .bin files beside it)
#            read by pisco's innosetup into a folder outside the repository, and removed: its 916 files' MD5s,
#            sizes and paths, its peak memory under 100 MB; then the Visual C++ runtimes out of its two Burn bundles
#            (a cab step), as cabextract gives them. Skipped without the installer or 25 GB free. Not a default step
#   galaxyown tests/galaxy-own.sh: GOG's own Galaxy64.dll of SDK 1.139.2 (GALAXY64: the owner's copy, Metro Exodus ships it), lifted as
#            it is with a program of our own that asks what a game asks at its start: it starts, nobody is signed in, the sign-in
#            fails as no client is there. Skipped without the DLL. Not a default step
#   tag      tests/gfx/tag.sh: Tag: The Power of Paint from the user's installer (TAG_SETUP), its session in headless
#            Chrome in strict mode: a PNG at every checkpoint, the menu close to the oracle's screenshot (an hour)
#   tagplay  tests/gfx/tagplay.sh: Tag played (T5) in Node: level2-paint in strict mode, its FMOD Ex calls against the
#            oracle's +snoop log, TAG.ini kept in the saves and read back (needs out/img-tag: the tag step)
#   ndplay   tests/gfx/ndplay.sh: Narbacular Drop played (M5): the level1-portals session in Node (both portals, out of
#            the cage; its sound not silent and the same on a second run; its FMOD calls against Wine's +snoop trace
#            when the oracle's is there), system.opt written by Quit and read again by a second run (SW_SAVES), then
#            the same in Chrome: the session's screenshots, and a reload that finds system.opt in OPFS (minutes)
#   images   tests/images.sh: app images (M6): `pisco build` of hello32 and, from the user's installer (ND_SETUP; skipped
#            without it), Narbacular Drop, each twice with empty caches (the same manifest digest), their shared base
#            layer, a registry-only rebuild that lifts, compiles and links nothing, then `pisco run` of the menu-to-level
#            session in Node with the nd step's checkpoints, and the image's registry read by advapi32 (minutes). The
#            nd, ndgfx and ndplay steps keep building from the installed folder with tools/build-app.sh
#   doom     tests/gfx/doom.sh: Doom as a console app in Node and Chrome (minutes)
#   doominput  tests/gfx/doominput.sh: Doom's controls by what the game does: shots, turns, moves, from keys, clicks
#            and mouse motion in Node (two sessions, classic and -modern controls; native doomgeneric given the same
#            events plays the same game), then in headless Chrome with DevTools input and a stand-in gamepad (minutes),
#            and by touch: the controls of its listing's [touch] on a phone's screen, with DevTools touch events
#   st       tests/gfx/st.sh: Microsoft's SimpleTriangleDesktop (Windows x64) in Chrome, and fixtures/msvc/eh.exe with
#            the real vcruntime140.dll in Node; skipped without the user-built sample (out/gdk-samples/local, from
#            tools/build-gdk-sample.sh) or the MSVC runtime DLLs (REDIST)
#   pbr      tests/gfx/pbr.sh: Microsoft's SimplePBR (Windows x64) in Chrome; skipped without the sample (built from
#            the SDKs in WINSDK by tools/build-gdk-sample-pbr.sh) or REDIST (minutes)
#   desireplay  tests/gfx/desireplay.sh: Desire (Windows x64, Direct3D 12) from the user's zip (DESIRE_ZIP) and REDIST, in
#            Node, strict: its calls until its main loop are Wine's, and its maze from Wine's seeds is Wine's (minutes)
#   mohaa    tests/gfx/mohaa.sh: Medal of Honor: Allied Assault's demo (Windows x86, OpenGL) from the user's download
#            (MOHAA_ZIP), in Node, strict, on the virtual clock: the logos to the menu, then into the level; its console
#            log and its sound against Wine's
#   strife   tests/gfx/strife.sh: Strife (Windows x86, Direct3D 11) from the user's installed game (STRIFE_DIR, and
#            Microsoft's three DLLs in REDIST_X86): its image built by `pisco build`, then the practice match against bots
#            that the image starts run in Node, strict, until the player is in it (40 minutes the first time; 5.7 GB of
#            memory as the match begins)
#   bioshock tests/gfx/bioshock.sh: BioShock Remastered (Windows x86, Direct3D 11) from the user's installed game
#            (BIOSHOCK_DIR) and its redistributables, built from a folder and started in Node, strict: Galaxy's
#            sign-in fails as without a client, its windows are made, and it stops at D3D11CreateDevice (15 minutes)
#   rottr    tests/gfx/rottr.sh: Rise of the Tomb Raider (Windows x64, Direct3D 11) from the user's installed game
#            (ROTTR_DIR): its code, six images, lifted and compiled for wasm64 with its recipe's choices, then started
#            in Node, strict: Galaxy's sign-in fails as without a client, Tobii finds no tracker, the Direct3D 11
#            device and its swap chain are made, and ROTTR_FRAMES frames are shown (default 900): the first function
#            nothing answers fails it (5 minutes)
#   luftrausers  tests/gfx/luftrausers.sh: LUFTRAUSERS (Windows x86, OpenGL 2.1) from the user's installed game
#            (LUFTRAUSERS_DIR) and Microsoft's C++ redistributable of 2010 (VC2010): its code, seven images, lifted and
#            compiled with its recipe's choices, then its session played in Node, strict, on the virtual clock: the
#            notices, the opening scene, the title and a flight that hits an enemy, Steam not found (6 to 13
#            minutes, 22 beside other work)
#   crimsonland  tests/gfx/crimsonland.sh: Crimsonland (Windows x64, Direct3D 11) from the user's installed game
#            (CRIMSONLAND_DIR): its code, four images, lifted and compiled with its recipe's choices, then its session
#            played in Node, strict: the title, the menu, the quests and the first quest, Steam not found, the profile
#            saved, a handful of pipelines (4 minutes)
#   preydemo tests/gfx/prey.sh prey-demo: the demo of Prey (Windows x86, id Tech 4: OpenGL with ARB programs) from the
#            user's download (PREY_DEMO), in Node, strict, on the virtual clock: from the start to the main menu, drawn
#            to the end, every record consistent (the first build: half an hour and more)
#   prey     tests/gfx/prey.sh prey: the same of the retail game with the 1.4 update, from the user's installed folder
#            (PREY_DIR): from the start to the game key dialog over the menu, no key
#   vvvvvv   tests/gfx/vvvvvv.sh: VVVVVV (Windows x86, SDL 2 on Direct3D 9) from the user's installed folder
#            (VVVVVV_DIR), in Node, strict, on the virtual clock: from its first start through the intro to a save and
#            back into it, every record consistent (the first build: about 3 minutes)
#   sottr    tests/gfx/sottr.sh: Shadow of the Tomb Raider (Windows x64, Direct3D 11) from the user's installed game
#            (SOTTR_DIR): its code, eight images, lifted and compiled for wasm64 with its recipe's choices, then
#            started in Node, strict, as rottr: Galaxy, the eye tracker, XeSS and GeForce Experience are not there, the
#            Direct3D 11 device and its swap chain are made, and SOTTR_FRAMES frames are shown (default 900)
#   mohaagfx tests/gfx/mohaa-chrome.sh: the menu and level sessions in headless Chrome, the still screens against the
#            oracle's screenshots (needs out/img-mohaa: the mohaa step; about an hour)
#   glffp    tests/gfx/gl-ffp.sh: OpenGL's fixed-function shader generator, every key validated by naga
#   glarb    tests/gfx/gl-arb.sh: ARB vertex and fragment programs translated to WGSL, every stage validated by naga,
#            and texts that are no program refused at the right place
#   glglsl32 tests/gfx/gl-glsl-x86.sh: GLSL 1.10 and 1.20 shaders of our own translated to WGSL, every stage validated by
#            naga, and what is no shader refused with its line
#   opengl   tests/gfx/opengl.sh: rt/windows-x86/opengl32.c on fixtures/opengl's scene, an OpenGL program of our own
#            (no game files): the combine environment, cube maps, texture coordinate generation, S3TC, ARB programs
#            with buffer objects, the stencil test, textures given in parts and levels, and copies of the window into
#            a texture; GLSL programs, framebuffer objects and blend equations. Strict in Node, every record
#            consistent; in Chrome, plain, with scale=2 and without texture-compression-bc, every pixel it reads back
#            is the one OpenGL's rules give
#            (fixtures/opengl/expected.txt). About a minute once built. Skipped without llvm-mingw
#   glglsl64 tests/gfx/gl-glsl64.sh: GLSL 1.10 and 1.20 shaders translated to WGSL (rt/windows-x64/gl_glsl.c), every stage
#            validated by naga, and texts that are not GLSL, or not done, refused at the right line, the preprocessor with it
#   opengl64 tests/gfx/opengl64.sh: rt/windows-x64/opengl32.c on fixtures/opengl64's scene, a 64-bit OpenGL 2.1 program of
#            our own (no game files): GLSL programs, vertices from memory and buffer objects, textures, a framebuffer
#            object, blending, the depth test, culling, the scissor, two windows. Strict in Node, every record
#            consistent; in Chrome, plain and with scale=2, every pixel it reads back is the one OpenGL's rules give
#            (fixtures/opengl64/expected.txt). Then its second scene (expected-more.txt): two contexts, mipmaps, textures
#            without alpha, large draws, and what GLSL's expressions mean. Half a minute once built. Skipped without llvm-mingw
#   longjmp64 tests/longjmp64.sh: setjmp and longjmp of a C runtime inside a 64-bit exe, and unwinding through a function in two parts
#            (fixtures/longjmp64), against what the same exe prints on Windows 11. A few seconds. Skipped without llvm-mingw
#   sdl64    tests/sdl64.sh: what SDL2, SDL2_mixer and mingw's C library ask of a 64-bit program's processor and system at
#            their start (fixtures/sdl64): RFLAGS through the stack, the x87's sine and cosine, hid.dll and opengl32.dll by
#            name, WASAPI at 44.1 kHz. Strict in Node. A quarter of a minute once built. Skipped without llvm-mingw
#   fna3d    tests/gfx/fna3d.sh: a program of our own on SDL2 and FNA3D (fixtures/fna3d), the libraries Super Hexagon
#            stands on: a 32-bit window, sound and events from SDL's Windows code, FNA3D's Direct3D 11 device looked up
#            by name, its shaders compiled at run time by Microsoft's HLSL compiler, lifted. Strict in Node, every
#            record consistent; in Chrome the pixels it reads back are Wine's (fixtures/fna3d/expected.txt). Skipped
#            without llvm-mingw or D3DCOMPILER32 (Microsoft's 32-bit d3dcompiler_47.dll: default ~/games/d3dcompiler32's,
#            then, in WSL, Windows' own, but not one that needs msvcp_win.dll, as Windows 11's); fetches SDL2 and FNA3D once;
#            minutes the first time
#   desire   tests/gfx/desire.sh: Desire's sessions in headless Chrome, strict: a PNG at every checkpoint, the still
#            screens close to the oracle's screenshots (needs out/img-desire: the desireplay step; half an hour)
#   xcl      tests/gfx/xcl.sh: XCL's console test title in Chrome, when it has been built into out/xcltitle-game
#   d3d11    tests/gfx/d3d11.sh: the Direct3D 11 fixtures (fixtures/d3d11: a triangle; a textured cube with depth,
#            an index buffer and constant buffers; render to texture with blending; a compute shader; levels, arrays,
#            cube maps, cleared unordered access views and the state read back; multisampling and queries; indirect
#            draws and a dispatch with their arguments on the GPU, BC1 and R8 levels), their HLSL
#            compiled by Microsoft's d3dcompiler_47.dll under Wine (D3DCOMPILER: ezEngine's release has it; skipped
#            without it or without Wine), run under Wine: what they print, their frames' checksums and the compute
#            shader's numbers, must be fixtures/d3d11/expected.txt; their pictures go to out/oracle/d3d11. Then the
#            seven lifted (rt/windows/d3d11.c), strict in Node, and with tools/shader-prep.mjs and Chrome
#            played against Wine's pictures and what they print
#   d3d11x86 the same seven as 32-bit programs (D3D11_ARCH=i686: llvm-mingw's i686 compiler, base/windows-x86): what
#            they print under 32-bit Wine and lifted must be the same expected.txt, their shots the same pictures.
#            Not a default step
#   d3d11many  tests/gfx/d3d11-many.sh: Direct3D 11 and DXGI for a 32-bit and for a 64-bit program from the same
#            sources, on fixtures/d3d11-many: a program of our own that starts as a game of 2016 does (dxgi.dll by
#            name, D3D11CreateDevice, the factory by way of the device's adapter, CreateSwapChain and
#            CreateSwapChainForHwnd), makes 309 shaders from bytecode it writes itself (no compiler, no Wine) and
#            draws 365 times a frame with them. Lifted on base/windows-x64 and on base/windows-x86, strict in Node:
#            both print fixtures/d3d11-many/expected.txt's lines, translate the 309 shaders at run time, and their
#            GPU traces show the same draws, each with the same state; the 32-bit one's display (an output, its
#            modes, ResizeTarget, full screen and back) prints its lines too. And swap12.c, a 64-bit Direct3D 12
#            program: three swap chains of a command queue, which the same file serves (expected-swap12.txt)
#   d3d11manygfx  the same in headless Chrome (WebGPU): the frame read back (its checksum, 52 pixels) is
#            expected.txt's for both, their shots are the same byte for byte. Not a default step
#   d3d11pools tests/gfx/d3d11-pools.sh: what the back ends send of Direct3D 11's buffers (web/gpu/sent.js), on
#            fixtures/d3d11-many/pools.c: 3,072 draws a frame from an immutable pool of 5.5 MiB, a default buffer
#            written a square a frame, a dynamic ring, constant buffers written each draw, and a staging texture
#            mapped without waiting each frame. Both widths, strict in Node with SW_GPU_VERIFY=1: expected-pools.txt's
#            lines, DXGI_ERROR_WAS_STILL_DRAWING answered, no write not reported, the pools sent in the first frame
#            only (the null back end counts what the page's would send); and --late, a write with no Map, said;
#            and --deferred: the squares recorded on a deferred context by a second thread, executed by the immediate
#            context (the lists' state kept and cleared as asked)
#   d3d11poolsgfx  the same in headless Chrome (WebGPU): the frame read back (its checksum, 10 cells) and the
#            measurements are expected-pools.txt's for both. Not a default step
#   d3d11cbs tests/gfx/d3d11-cbs.sh: what Direct3D 11's buffers with slots from the slabs cost, on
#            fixtures/d3d11-many/cbs.c (50,000 constant buffers made, a fifth of them written: 3,072 writes a frame,
#            two buffers 32 times a frame each; immutable ones and one never written drawn with) and dyn.c (1,400
#            dynamic vertex and index buffers, 83 MiB, written once; 64 written twice a frame with DISCARD, one a
#            square at a time with NO_OVERWRITE) and offs.c (the same constant buffers at other places draw by draw,
#            up to 13 in a draw, one of 8 KiB, one too small), moves.c (default buffers written 416 times a frame, a draw
#            after each: they move to the slabs) and stays.c (copies with one that moved, buffers that must not move,
#            one of 64 KiB written 1,024 times in a batch) and clears.c (buffers cleared between draws, writes and
#            copies, three copies a frame read in the next); these three also with small buffers, which begin there. Both widths, strict in Node with SW_GPU_VERIFY=1 and
#            SW_D3D11_STATS=1: expected-<program>.txt's lines, no write not reported, the buffers' guest memory and the
#            GPU buffers the page would make at most 24 MiB each for cbs, offs and moves, 128 for dyn, 32 for stays,
#            no wait for the GPU in a frame but for stays and clears
#            (stays: at most 80 in its 4 frames, 279 when a buffer had two slots at most)
#   d3d11cbsgfx  the same in headless Chrome (WebGPU): every cell of the frame read back right, its checksum; for offs
#            the pipelines with a layout of their own, few bind groups, the draws left out. offs and moves again
#            with --late: drawn while 16 lists' bytes are still to come home. Not a default step
#   d3d11formats  tests/gfx/d3d11-formats.sh: what a Direct3D 11 game needed between presenting frames and its
#            menu being drawn in a page, on fixtures/d3d11-formats: a 32-bit program of our own, marked
#            large-address-aware and run from a folder. It reserves memory until a region is above 2 GiB, starts a
#            thread that sleeps, waits and reads files there (one of WINDOWS/system32 below the folder, one of
#            65 MiB), draws into a render target of signed bytes and shows it, a texture of alpha only and a
#            block-compressed one of 8 MiB. Strict in Node: fixtures/d3d11-formats/expected.txt's lines but the
#            GPU's, 4 shaders translated, no record inconsistent; and a capture that a session's shot starts
#            (SW_GPU_CAPTURE_AT) drawn again by the null back end. And built with a recipe that names a display of 1300x760: the sizes its DXGI output offers
#            are the listed ones that fit it and its own. And a folder listed into memory above 2 GiB
#   d3d11formatsgfx  the same in headless Chrome (WebGPU): all the lines (22 pixels read back), no
#            WebGPU error, the large file read by pieces (fewer than 200 requests); and two frames captured there
#            (SW_GPU_CAPTURE) drawn again in Chrome: no exception, the same picture. GPU=host: on the machine's GPU.
#            Not a default step
#   belowroot  tests/below-root.sh: a Windows program that lies below its game's root folder and reads the folders
#            beside it by names that climb there, run from that folder without an image (SW_ROOT), on
#            fixtures/below-root: in Node twice (what it kept is found again), at another place on the drive and as an
#            image whose recipe takes folders by their names and a file out of an archive that is an input of its own,
#            and says the folder the program starts in; and in headless Chrome, twice and the image, when it is there
#   filewaits  tests/file-waits.sh: an app's threads use files while one thread's read waits for the disk or the server,
#            600 ms each time: no other call waits for it, four reads by one handle go on together, and a file closed,
#            renamed, deleted or written while it is read is read well; in Node and, with Chrome, in the page
#   userfolders  tests/user-folders.sh: what a Windows program writes under its user's folders is kept between runs
#            (docs/spec/platforms/windows.md#what-is-kept), on fixtures/user-folders: a program of our own, 32-bit
#            and 64-bit, that counts its runs in the folders the shell names (application data, documents, saved
#            games, the profile), writes a save of 300,000 bytes beside the last one and renames it over it, deletes
#            a note, leaves a file open as it quits, and writes temporary files. Three runs in Node with one
#            SW_SAVES folder: the second and third find what the run before wrote, whole, and no temporary file
#   userfoldersgfx  the same in headless Chrome: three runs with one browser profile and one port (OPFS); then a save
#            the browser has no room for (tests/failed-store.mjs): the page says so over the picture, and stores it later
#   registrykept  tests/registry-kept.sh: what a Windows program changes under HKEY_CURRENT_USER is there in its next
#            run (docs/spec/platforms/windows.md#the-registry), on fixtures/registry-kept: a program of our own, 32-bit
#            and 64-bit, that writes over a value it was given, deletes a value and a key, makes a key, by the A and
#            the W functions, and says what it finds. Three runs in Node with one SW_SAVES folder, each finding what
#            the run before left; 60 values in a row stored once, a second later, though the run is killed then; the
#            same on a virtual clock; without SW_SAVES every run is as the first
#   registrykeptgfx  the same three runs in headless Chrome, with one browser profile and one port (OPFS)
#   longestframe  tests/longest-frame.sh: a recipe's [quirks] longest_frame, on fixtures/longest-frame: a 32-bit
#            program of our own that presents frames with Direct3D 11 and reads four clocks around six long ones,
#            strict in Node on the host's clock. Built without a recipe every clock moves by all of each. Built with
#            a recipe that says 50 ms, the frame in which the frame thread waits (no time-out) for a thread that
#            sleeps 300 ms, or waits them in a select, is 50 ms on the four clocks and for that thread; what the
#            frame thread sleeps, waits out or reads the clock through passes in full; no clock goes back. The same as a 64-bit program. On a
#            virtual clock the quirk does nothing
#   poolfirst  tests/pool-first.sh: a recipe's [quirks] pool_work_first, on fixtures/pool-first: a program of our own, at 32
#            and 64 bits, that gives work to the thread pool by each of the three calls and says, right after the call,
#            whether the callback has returned; strict in Node. Built without a recipe it never has. Built with a recipe
#            that says 1000 ms a callback of 100 ms has, also one that closes its own work and one that gives work itself;
#            one that needs what its giver does afterwards, or holds, has not, and the call took its 1000 ms; 100 pieces
#            of work from four threads all have. On a virtual clock the same, and the times to the millisecond, twice
#   oneprocessor  tests/one-processor.sh: a recipe's [quirks] one_processor, on fixtures/one-processor: a 32-bit program of
#            our own whose lock is a plain read and a plain write. Four threads that take it 20,000 times each are never in
#            it together, events and callbacks go on, and a thread that computes leaves the others their turn: ten runs,
#            strict in Node, five on the host's clock and five on a virtual one
#   vsync9   tests/gfx/d3d9-interval.sh: Direct3D 9's Present waits for the display as the app asked when its
#            device was made or reset (PresentationInterval), on fixtures/d3d9's interval.c: a 32-bit program of our
#            own that resets its device for each interval, presents empty frames for half a second and says how
#            many of a 60 Hz display's vertical blanks a frame took. Strict in Node on the host's clock: none for
#            IMMEDIATE, one for DEFAULT and ONE, two to four for TWO, THREE and FOUR, and a frame later than its
#            blank shown at once. Built with a recipe that says [quirks] vsync = "forced": one, whatever it asked.
#            With SW_PACE=off nothing waits, nor on a virtual clock. On a display that counts its refreshes (tests/display.mjs)
#            the presents go by those at 58 Hz, and stay at about 60 a second at 120 and 144 Hz, at 30 and where they stop. And the Node host's own output: the program
#            traced into pipes whose reader is busy for 3 s ends with exit code 0, every line read
#   window9  tests/gfx/d3d9-window.sh: a window, the display's mode and the mouse around a full-screen Direct3D 9
#            device and DirectInput's exclusive mouse, on fixtures/d3d9's window.c: a 32-bit program of our own,
#            strict in Node on a virtual clock, with a session that moves the mouse. The window CreateWindowEx
#            makes from AdjustWindowRect's rectangle has the client area asked, with a border or a dialog frame
#            alone too. A style written while the window is full screen leaves its client area the mode's and is its
#            frame once the device is windowed. The display's mode is the desktop's again once a full-screen device
#            is released or its window destroyed. A window that device left has the frame of a style written
#            then at once, and no mode to put back: a second window's device's mode, or one the app set since,
#            stays when it is destroyed or gets a device again. The window gets no mouse messages while DirectInput
#            holds the mouse exclusively, and gets them again once that device is released, unacquired first or
#            not. Its lines must be fixtures/d3d9/expected-window.txt
#   d3d11draws  tests/gfx/d3d11-draws.sh: draws of a Direct3D 11 game's first level that WebGPU refused as the back
#            end gave them, and their neighbours, on fixtures/d3d11-draws (a 32-bit program of our own): depth drawn
#            with a target bound and no pixel shader, pixel shaders with fewer or more outputs than targets, a write
#            mask of 0, targets of mixed formats; comparisons against R32_FLOAT, R16_UNORM and depth textures through
#            float views (point, linear, sample_c, sample_c_lz, and read without comparison in the same frame);
#            blending into R32_FLOAT, R16_FLOAT, R32G32_FLOAT and R32G32B32A32_FLOAT targets; draws while another
#            thread lets go of buffers; draws of patches, left out and counted; an R11G11B10_FLOAT target drawn and blended into, its levels made,
#            one resolved, one cleared through an unordered access view; a vertex shader that reads 11 storage buffers,
#            one through a texture (views of whole rows of it and parts of them, written between reads), also with no pixel shader and a target bound; depth clipping off and on; five targets of 40 bytes a pixel; constant buffers one after another at one address. Strict in Node: fixtures/d3d11-draws/expected.txt's lines but the GPU's, 24
#            shaders translated, no record inconsistent (a draw with no pipeline state in its list is one)
#   d3d11drawsgfx  the same in headless Chrome (WebGPU): all the lines (its targets read back), no WebGPU error, no
#            draw skipped but those of patches and of a view too large; then again without float32-blendable (the page's without=). GPU=host: on the machine's
#            GPU
#   d3d11queries  tests/gfx/d3d11-queries.sh: the answers of Direct3D 11's queries, which the back end writes while it
#            reads on, on fixtures/d3d11-queries (a program of our own), for both widths: a query over several batches,
#            begun again or let go before its answer, 40 batches of them at once, events and timestamps after one, a read
#            back and a ResizeBuffers while answers are due, a count and a copy in the first part of a batch sent in
#            parts (there before the last part's; an event there done only with the whole batch). Strict in Node, the
#            null back end answering 0, 5 and 40 ms late (SW_GPU_COUNTS): the lines of
#            fixtures/d3d11-queries/expected.txt, at most 16 answers owed at once. A loop that asks until the answer is
#            there asks 20,000 times at most (the thread sleeps between the asks), and asks made once each or 10 us apart never sleep.
#            And buffers read back (reads.c, expected-reads.txt), whose bytes come so late too: mapped at once, frames
#            later, copied into twice, without waiting, written by the CPU or let go meanwhile
#   d3d11queriesgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host), with its read backs held so that
#            a batch's parts answer one after the other, and with the device lost
#   devicelostgfx  tests/gfx/device-lost.sh: the GPU's device lost while a texture is read back, in headless Chrome, on
#            fixtures/device-lost (four programs of our own): Direct3D 11 in a Map, a query's poll and a wait for all
#            that was sent, Direct3D 9 and OpenGL in a read; and with Chrome's GPU process ended: each is told, and ends
#   d3d11times  tests/gfx/d3d11-times.sh: Direct3D 11's timestamp queries, on fixtures/d3d11-times (a program of our own that
#            measures its draws with them), for both widths: strict in Node, where a timestamp is the CPU's time:
#            fixtures/d3d11-times/expected.txt; on a virtual clock the same records twice
#   d3d11timesgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host), where they are the GPU's: twice the
#            work takes about twice the time, nothing next to none; without timestamp-query; with the device lost
#   d3d12    tests/gfx/d3d12.sh: Direct3D 12's front end (rt/gdk/d3d12.c) on five programs of our own (fixtures/d3d12): copy.c,
#            buffers copied and fences; objects.c, where a texture's parts lie in a buffer, its levels, private data,
#            versioned root signatures and the adapter, as on Windows 11; patches.c, patches of 3
#            points as triangles; rows.c, a constant buffer read past its declared size; lists.c, unordered access views cleared, command signatures and ExecuteIndirect, array
#            slices as targets and cleared together. Strict in Node: their lines but the GPU's, and in the GPU trace the
#            arguments' places and the slices each clear names; needs llvm-mingw, and is skipped without it
#   d3d12gfx  the same, and sm6.c (shader model 6: a geometry shader, elements of 16 bits written by a pixel shader), in headless Chrome and, where its add-on
#            is built, on the native host (WebGPU; SwiftShader without GPU=host): the bytes a clear leaves in a buffer only
#            the GPU sees, the groups two indirect dispatches ran, the texels of each slice, the rows of a constant buffer
#   viewplaces  tests/viewplaces.mjs: a structured or raw buffer's view that starts anywhere (web/gpu/dxbc2wgsl.js viewsAnywhere)
#   uavclear  tests/uavclear.mjs: the bytes a clear of a buffer's view writes, by format (web/gpu/dxbc2wgsl.js bufferClear)
#   d3d11early  tests/gfx/d3d11-early.sh: pixel shaders tested before they run (docs/spec/shaders.md#the-tests-before-the-shader),
#              on fixtures/d3d11-early, 64 and 32 bit, in Node: the records alone; needs llvm-mingw, and is skipped without it
#   d3d11earlygfx  the same in headless Chrome (WebGPU): the pixels counted behind a wall, with and without the attribute
#   d3d11typed  tests/gfx/d3d11-typed.sh: Direct3D 11's typed buffers by their views (docs/spec/shaders.md#typed-buffers),
#            on fixtures/d3d11-typed (a program of our own that writes its compute shaders): strict in Node, its lines but
#            the GPU's, its shaders translated, no record inconsistent
#   d3d11typedgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): 35 formats read through a view
#            whose first element is the 3rd, 32 written so, one added to, one of 12 bytes an element after each of three
#            writes of its buffer, and 480 draws of one pipeline state, each of a buffer made before it, in four
#            formats, and 16 whose views' places are part of the pipeline: fixtures/d3d11-typed/expected.txt; the views'
#            formats worked out only where a view is another
#   uploadsgfx  tests/gfx/uploads.sh: web/gpu/uploads.js in headless Chrome: 300 segments of writes through mapped buffers, each
#            buffer the same as its twin written by writeBuffer. Skipped without Chrome
#   floatscangfx  tests/gfx/floatscan.sh: the back end's debug aid ?floatscan= (web/gpu/floatscan.js) in headless Chrome:
#            the NaN, infinities, values below 0 and over the limit it finds in textures of 7 float formats
#   d3d11numbers  tests/gfx/d3d11-numbers.sh: SV_VertexID and SV_InstanceID in Direct3D 11's draws (docs/spec/shaders.md),
#            on fixtures/d3d11-numbers (a program of our own): strict in Node, its lines but the GPU's, its 10 shaders
#            translated, no record inconsistent
#   d3d11numbersgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): 18 draws from first and base
#            vertices and first instances, one with elements of another kind of number than the shader's inputs, one whose
#            layout names an input twice, two into targets of another kind of number than the pixel shader's outputs,
#            three whose pixel shader reads inputs the vertex shader does not give; what each vertex shader had:
#            fixtures/d3d11-numbers/expected.txt; and a second start from the first one's record of pipelines
#   d3d11points  tests/gfx/d3d11-points.sh: geometry shaders that make a triangle strip of each point (docs/spec/shaders.md),
#            on fixtures/d3d11-points (a program of our own): strict in Node, its lines but the GPU's, its 6 pairs of
#            shaders translated
#   d3d11pointsgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): 13 draws, 2 of them left out and
#            named; what was drawn: fixtures/d3d11-points/expected.txt
#   d3d11layers  tests/gfx/d3d11-layers.sh: shaders that choose the layer of the target, and geometry shaders that pass a
#            triangle on (docs/spec/shaders.md), on fixtures/d3d11-layers (a program of our own): strict in Node, its lines
#            but the GPU's, its shaders translated
#   d3d11layersgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): instanced triangles into the slices
#            of volumes, arrays, a cube's level and a depth array: fixtures/d3d11-layers/expected.txt; and a second start
#            from the first one's record of pipelines; and one draw of few and of many rectangles (several layers a pass, or one)
#   d3d11geometry  tests/gfx/d3d11-geometry.sh: geometry shaders that make triangles of triangles and lines
#            (docs/spec/shaders.md), on fixtures/d3d11-geometry (a program of our own): strict in Node, its lines but the
#            GPU's, 7 pairs of shaders translated and an eighth refused by name
#   d3d11geometrygfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): lists and strips, indices,
#            instances, the GPU's arguments, packed vertices, into the slices of an array, and the primitives' numbers: fixtures/d3d11-geometry/expected.txt; and a
#            second start from the first one's record of pipelines
#   d3d11writes  tests/gfx/d3d11-writes.sh: buffers a draw's pixel shader writes and the next draw reads (docs/spec/shaders.md),
#            on fixtures/d3d11-writes (a program of our own): strict in Node, its lines but the GPU's, its 11 shaders
#            translated
#   d3d11writesgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): read through a view, as vertices,
#            indices and an indirect draw's arguments; written and read at once; nothing bound: fixtures/d3d11-writes/expected.txt
#   d3d11targetless  tests/gfx/d3d11-targetless.sh: draws with neither a render target nor a depth buffer, whose pixel shaders
#            write buffers and textures, and draws that read a texture that is written (docs/spec/shaders.md), on
#            fixtures/d3d11-targetless (a program of our own): strict in Node, its lines but the GPU's, its 28 shaders translated
#   d3d11targetlessgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): buffers and textures of six
#            kinds and a volume written, read by the next draw, dispatch or copy; draws in order; a volume, an array and a depth buffer
#            read by draws into them: fixtures/d3d11-targetless/expected.txt; and a second start from the first one's record
#            of pipelines
#   d3d11alike  tests/gfx/d3d11-alike.sh: a picture drawn where the depth is equal to that of another vertex shader
#            (docs/spec/shaders.md), on fixtures/d3d11-alike (a program of our own): strict in Node, 4 shaders translated
#   d3d11alikegfx  the same in headless Chrome (WebGPU; a Mac's GPU with GPU=host is the one that differed): 9 pairs of
#            shaders, every pixel drawn: fixtures/d3d11-alike/expected.txt
#   d3d11copies  tests/gfx/d3d11-copies.sh: copies between textures of two formats (docs/spec/host.md), on fixtures/d3d11-copies
#            (a program of our own): strict in Node, its lines but the GPU's, all records consistent; needs llvm-mingw
#   d3d11copiesgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): between block-compressed formats and
#            ones with a texel as large as a block, in typeless families, small levels, slices, volumes, boxes that reach
#            outside or are empty, depths, 256 tiles in a frame: every block read back: fixtures/d3d11-copies/expected.txt
#   d3d11views  tests/gfx/d3d11-views.sh: Direct3D 11's textures seen through views (docs/spec/shaders.md), a program of
#            our own, in Node (needs llvm-mingw and the built tools)
#   d3d11viewsgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): a pixel shader writes textures of
#            five formats, compute shaders integers into textures of four, and atomics; numbers of another kind than
#            the view's are stored and read; a volume of blocks is read; nine views of other formats
#            are read, by loads and through a filter, and a stencil; a depth buffer's levels and layers, of which only
#            those written since are copied; float textures compared as depths after each kind of write; compute
#            shaders with constants at another place each dispatch; all read back and compared
#            (needs Chrome too)
#   d3d11pipes  tests/gfx/d3d11-pipes.sh: a Direct3D 11 program that keeps meeting new pipeline states, as a game does
#            while it plays (docs/rendering.md#pipelines), on fixtures/d3d11-pipes, for both widths: 400 pipelines
#            of WebGPU, 20 new a frame. Strict in Node: fixtures/d3d11-pipes/expected.txt's lines but the GPU's, its
#            104 shaders translated, and the null back end's count of 400 different pipelines
#   d3d11pipesgfx  the same in headless Chrome (WebGPU; SwiftShader without GPU=host): the frame read back, 400
#            pipelines made, most asked for ahead of their draws, none skipped; then a second run with the page's
#            storage kept (the record warmed up, the shaders from the page's store, the same frame), a third with
#            the store emptied (the record's pipelines made as the app makes their shaders), and one of an image
#            pisco build made from a recipe with [shaders] pipelines and pipeline_wait (both read by the page)
#            measurements are expected-pools.txt's for both, drawn on the immediate context and from deferred
#            contexts' lists. Not a default step
#   gpureplay tests/gfx/gpu-replay.sh: GPU captures (SW_GPU_CAPTURE, web/gpu/capture.js) of 3 frames of
#            fixtures/d3d11-many's many64.exe and pools32.exe, after 30 and 8, replayed by the null back end
#            (tools/gpu-replay.mjs): many64.exe's window has the live run's trace, line for line but for what was sent;
#            pools32.exe's 9,216 draws, nothing inconsistent; a capture folder outside out/ refused; a replay whose
#            back end stops says where it stands, and the null back end wakes the ring's writer a few times for 3,000
#            records that wait for nothing, its trace as it was; pipelines with a stencil test in both back ends
#            (tests/replay.mjs)
#   drawcost tests/drawcost/run.sh: the page's back end (web/gpu/backend.js) in Node over a device that only counts,
#            drawing captures of fixtures/d3d11-many's record64 (a game's counts: 2,353 draws a frame), pools32 and
#            many64 again, twice each: the same calls to the device, in the same order (a hash of them all), the
#            same draws, no WebGPU error; the back end's time a frame and a draw printed, not checked
#   gpureplaygfx  the same captured in headless Chrome and replayed there (tools/gpu-replay.mjs --chrome): the
#            replay's last frame is the live run's, byte for byte; and the Node capture draws the page's. Not a
#            default step
#   d3d11w64 the same, the seven built as wasm64 with the high heap (D3D11_WIDTH=wasm64): their resources, the GPU ring
#            and the fences above 4 GiB. Needs the wasm64 C library (tools/setup-toolchain.sh wasm64). Not a default step
#   vulkan   tests/gfx/vulkan.sh: the Vulkan fixtures (fixtures/vulkan: buffer copies, fills and updates, fences, an
#            image cleared and copied through buffers with rows not 256 bytes long; a triangle from a vertex buffer
#            with push constants, again with a viewport of negative height; 4,800 draws with push constants of their
#            own, and four whose fragment shader reads them from offset 64 only (vkQuake's fog); a compute shader with storage and
#            uniform buffers, push constants and a specialization constant, then its device-local storage buffer
#            read and written by copies that go through memory (offsets not multiples of 4, a fill, an image's rows
#            of 7 and 6 bytes); three levels of two images sampled
#            through a combined image sampler and a separate sampler), their GLSL compiled by glslangValidator. The
#            same C built for this machine is the oracle: on its Vulkan (MoltenVK on a Mac; a runner has none, which
#            the line says) and on Chrome's SwiftShader it must print fixtures/vulkan/expected.txt. Then the Windows
#            programs lifted (vulkan-1.dll: rt/windows-x64), strict in Node, and with tools/shader-prep.mjs and Chrome
#            against what they print and the oracle's pictures; each part and program said PASS or FAIL
#            (VULKAN_PARTS=oracle,node,chrome chooses). Skipped without glslangValidator, Vulkan's headers or
#            llvm-mingw (`fixtures/vulkan/build.sh can`); its Chrome part without spirv-opt (tools/setup-toolchain.sh
#            spirv), naga or Chrome, which the line says
#   rays     tests/gfx/rays.sh: ray queries through Vulkan (fixtures/vulkan/vkrays.c) on this machine's Vulkan driver, and
#            lifted, through Vulkan and Direct3D 12 (fixtures/d3d12/rays.c), on the native host (docs/native-host.md), with the other Vulkan fixtures there; and without ray queries.
#            Needs a driver with ray queries (Mesa's llvmpipe from 24.3 on) and tools/build-native-gpu.sh. Not a default step
#   window   tests/gfx/window.sh: the native host's window on Xvfb (fixtures/vulkan/vkwindow.c): its picture, the keys and
#            the mouse the app is told of, closing it; and its sound's reader. Needs tools/build-native-gpu.sh, a Vulkan
#            driver that shows in an X window (Mesa's llvmpipe), Xvfb and libxkbcommon-x11-0. Not a default step
#   vulkanw64  the same, the four built as wasm64 with the high heap (VULKAN_WIDTH=wasm64): the memory they allocate,
#            the GPU ring and the fences above 4 GiB, as No Man's Sky's 8 GB need. Also needs the wasm64 C library
#            (tools/setup-toolchain.sh wasm64). Not a default step
#   rtshaders  tests/gfx/runtime-shaders.sh: shaders without a translation in the image, translated by the GPU back end
#            at run time (web/gpu/dxbc2wgsl.js): fixtures/d3d11-runtime draws with three DXBC shaders of ezEngine's
#            release (its zip, EZ_ZIP); in Node the null back end translates them, in Chrome the page does, and the frame
#            is the same, byte for byte, as with their WGSL made ahead of time. Needs no Wine. Not a default step
#   picture  tests/gfx/picture.sh: the host's picture options (docs/rendering.md) on fixtures/d3d9's scene, a Direct3D
#            9 program of our own (fixed function: no shader compiler, no game files). Strict in Node, every record
#            consistent; then in Chrome plain, with scale=2 and 4, aniso=16, both, and present=display: what the app
#            wrote into a target and drew on whole pixels reads back the same each time (fixtures/d3d9/expected.txt),
#            a render scale puts pixels between two colours on a slanted edge and in a target read back, its shot is
#            that many times the size and, averaged, the plain one but for the edges, anisotropy shows level 0 of
#            the ground's texture on more pixels, and the display-pixel present leaves the frame as it was. The old
#            draw and ring reader (SW_GPU_DRAWS=before) give the same lines in Node and the same shots, plain and at
#            scale=2. Skipped without llvm-mingw
#   d3d9pixels  tests/gfx/d3d9-pixels.sh: what Direct3D 9's state looks like once it is drawn: 297 squares of a program
#            of our own (fixtures/d3d9/pixels.c), each with one piece of state (fog, texture stages, lights, transforms,
#            blending, the alpha, depth and stencil tests, shader instructions from vs_1_1 to ps_3_0, fans, strips,
#            points, lines), a pixel of each read back. The colours (fixtures/d3d9/expected-pixels.txt) were worked
#            out from Direct3D 9's documentation, not recorded. Strict in Node, every record consistent; then in
#            Chrome, where every square must have its colour (PIXELS_PARTS=node,chrome chooses). Skipped without
#            llvm-mingw
#   ddraw    tests/gfx/ddraw.sh: DirectDraw 4 and Direct3D 6 on a program of our own (fixtures/ddraw/ddraw.c): a flipping
#            chain, surfaces locked and copied, a scene drawn, read back and written over. What it prints must be what it
#            printed under Wine (fixtures/ddraw/expected.txt): strict in Node the lines that need no GPU, then in Chrome
#            every line; and Flip and WaitForVerticalBlank wait for the refreshes a display counts
#            (DDRAW_PARTS=node,display,chrome chooses). Skipped without llvm-mingw
#   audio    tests/audio/run.sh: the XMA2 / Opus decoders (builds FFmpeg's the first time)
#   wasapi   tests/audio/wasapi.sh: fixtures/wasapi (WASAPI's shared mode, polled and event-driven) in Node, strict:
#            what it prints Wine's (fixtures/wasapi/expected.txt) on the virtual and the host's clock, its two tones
#            the same samples on two runs, their course Wine's recording's when the oracle's is there; with --threads
#            (each tone on a thread of its own) the same lines, and the recording several threads wrote (SW_AUDIO_WAV)
#            the same two seconds and the same samples, twice
#   xaudio2  tests/audio/xaudio2.sh: fixtures/xaudio2 (XAudio2's callbacks: the engine's passes of 10 ms with and without
#            a voice, a tone fed from OnVoiceProcessingPassStart, the engine stopped and started) as a 64-bit program in
#            Node, strict, on the host's clock: its lines fixtures/xaudio2/expected.txt, the recording a second of the
#            tone without a gap
#   winaudio tests/audio/winaudio.sh: fixtures/winaudio (winmm's wave output with its four kinds of callback, loops,
#            pause and reset; DirectSound 8's buffers, Lock across the end, notifications and a buffer refilled by
#            halves; COM's DirectSound class; msacm32; capture devices: none) as a 32-bit program in Node, strict: its
#            lines fixtures/winaudio/expected.txt on the virtual clock (the host's: but the times), the tones of its
#            recording fixtures/winaudio/tones.txt (tests/audio/tones.py), the same samples on two runs; built for 64
#            bits, the same lines and tones up to COM's classes; at both widths a stream on the host's clock, which a
#            thread fills while it plays, recorded whole: 3 seconds of counted frames, none missing, none twice
#   xaudio27 tests/audio/xaudio27.sh: fixtures/xaudio27 (XAudio2 2.7, made with CoCreateInstance: PCM, Microsoft's ADPCM,
#            a loop inside a buffer, a stream fed from OnBufferEnd, a submix voice, an output matrix, a ratio, a voice
#            used again, a callback that wants a lock of the app's, one that sleeps (the clock moves inside
#            a mix: rt/mixer.c), one that waits for a lock whose owner computes, beside a wait of 24 days, two engines)
#            as a 32-bit program in Node, strict: its lines on the virtual clock and on the host's, its tones, and the
#            same samples on two runs
#   dsound3d tests/audio/dsound3d.sh: fixtures/dsound3d (DirectSound's 3D sound: a 3D primary buffer and its listener,
#            mono 3D buffers; the references of each interface, what DirectSound 8's device, DirectSoundCreate8's
#            and COM's, does not make, the settings at once and deferred, vectors that are no numbers, what the
#            setters and SetAllParameters refuse, DirectSound closed and opened again, buffers that are not whole
#            frames) as a 32-bit program in Node, strict: its lines fixtures/dsound3d/expected.txt on the virtual
#            clock and on the host's, and from its recording (tests/audio/tones.py) each scene's tone with the levels
#            of the two speakers, fixtures/dsound3d/tones.txt: a buffer that plays on, and is moved, while only its 3D
#            interface is held, distance, the greatest distance with and without DSBCAPS_MUTE3DATMAXDISTANCE, the
#            side, the cone, the Doppler shift, what is heard after a vector that is no number, a buffer of 5 frames
#            and a half looped; every sample a number, the same samples on two runs. Not compared with Wine yet
#   ring     tests/audio/ring.mjs: web/browser/audio-worklet.js against a mixer in JavaScript that does what
#            rt/mixer.c's does, on a made-up time: a sound card 200 millionths fast and slow for 20 minutes, no frame
#            lost, repeated or silent and the frames between the two held; a late mixer, a held clock, a stopped card
#   soundreturn tests/audio/after-return.sh: fixtures/winaudio playing in headless Chrome while the page goes to
#            another one and comes back (the browser's Back, then Forward), and is stopped and woken as a tab in the
#            background is: its sound goes at full speed again
#   fmodex   tests/audio/fmodex.sh: fixtures/fmodex, a program of ours driving the user's own fmodex.dll (FMOD Ex
#            4.44, from BioShock Remastered: FMODEX_DLL, its sound banks FMODEX_BANKS) lifted with it, in Node,
#            strict, on the virtual clock, with each output FMOD has (DirectSound, WinMM, its own WAV writer, none,
#            the one it picks, WASAPI: not there, as on Windows XP): what FMOD says, and the tones, the bank's sound
#            and the reverb's tail in the recording at the times the program says. Skipped without the DLL
#   dinput64 fixtures/dinput64: DirectInput 8 in a 64-bit program, its answers compared with those of real Windows
#   rawinput tests/rawinput.sh: fixtures/rawinput (raw input as ezEngine reads it) in Node, strict, playing its
#            session: each key and mouse event as WM_INPUT and as the legacy message (and TranslateMessage's
#            WM_CHAR), then with RIDEV_NOLEGACY and
#            the mouse removed; what it prints fixtures/rawinput/expected.txt, twice. Then once as a 32-bit program
#   smallcalls tests/smallcalls.sh: fixtures/smallcalls, nine small Windows functions (DirectInputCreateEx, lstrcpynA, CreateCursor,
#            DestroyCursor, GetWindowInfo, OffsetRect, SendInput, SetCaretPos, wsprintfW) and what each says of a wrong
#            argument, as a 64-bit and a 32-bit program in Node, strict; which cursors are blank; what is refused is logged once.
#            The lines are Windows' own but for SendInput's (.github/workflows/answers-windows.yml compares them there)
#   codepages tests/codepages.sh: fixtures/codepages, MultiByteToWideChar and WideCharToMultiByte with UTF-8, broken UTF-8 and
#            code pages named by their number, as a 64-bit and a 32-bit program in Node, strict. The lines are Windows' own
#            (.github/workflows/answers-windows.yml)
#   steer    tests/steer.sh: the same program kept open in headless Chrome (tools/run-chrome.mjs with STEER=1) and
#            steered from outside with tools/steer.mjs: a key, relative mouse motion, a click, a screenshot, an
#            expression; tools/where.mjs samples its threads
#   chromeends  tests/chrome-ends.sh: tools/run-chrome.mjs leaves no Chrome and no temporary profile behind when it ends by
#            itself or by its time limit, when its output is closed (`| head`), at SIGTERM (at once too), SIGHUP and SIGINT, when its
#            Chrome is ended first, and when there is none to start; a run beside it and another Chrome live on.
#            Skipped without Chrome
#   clockthreads  tests/clockthreads.sh: fixtures/clockthreads (a thread that calls Sleep(10) in a loop, one that
#            sleeps and signals the main thread, one that spins on Sleep(0), while the main thread presents 120
#            frames) in Node, strict, on the virtual clock: the times it prints are the frames times 16.667 ms plus
#            what the main thread waited and slept (fixtures/clockthreads/expected.txt), twice; also beside a thread that
#            waits 24 days, to which the clock must not jump while another computes, reads the clock or sleeps 0
#            Then the page's clock on the host's time, read by four threads: never a time before one another has read
#            (also beside a thread whose clock is 2 s ahead or behind: nobody is held up)
#   threadsend  tests/threads-end.sh: what a guest thread held goes with it and what it did last is kept, on
#            fixtures/threads-end (320 threads started and ended, up to eight at once, then 64 at once, then 40, none of them refused): in Node its numbers, lines and
#            files, and on Linux how many threads the process had at once (an ended thread's worker goes); in headless Chrome (skipped without) the same, the files stored by the page, and Chrome's count
#            of the page's workers, which must be back at the pool's and the main thread's at the end; and in a page
#            that gives no more workers, one refusal after some 10 s and the next at once; and none by a page that is busy for 12 s
#   heaps    tests/widths.sh heaps: the process heap from eight threads at once, on fixtures/heaps: each block's bytes and
#            size, blocks another thread frees, threads that end (docs/memory.md)
#   waits    tests/waits.sh: what a signal does to the threads that wait, on fixtures/waits (a program of our own, at 32
#            and 64 bits), strict in Node on the host's clock and a virtual one: a thread that waits goes on when
#            SetEvent is followed at once by ResetEvent, one of four for an auto-reset event and all four for a
#            manual-reset one; the same for PulseEvent; waits for any and all of two events; a semaphore released by
#            two; 1,500 signals against waits of 1 ms, none lost; waitable timers (once and periodic, by date, cancelled,
#            among other handles, a time limit before the timer's time); a mutex. Each run prints fixtures/waits/expected.txt
#   apcs     tests/widths.sh apcs: calls queued to a thread (QueueUserAPC) and the waits that make them, on fixtures/apcs (a program
#            of our own, at 32 and 64 bits), strict in Node: SleepEx, WaitForSingleObjectEx, SignalObjectAndWait, a completion
#            port; a plain wait leaves them; before a thread starts and after it ended; then the service control manager,
#            which has no service. expected.txt is Windows 11's
#   slots    tests/widths.sh slots: thread-local slots, on fixtures/slots (a program of our own, at 32 and 64 bits), strict in
#            Node: 1,088 of TlsAlloc and 4,079 of FlsAlloc, then a refusal, said once in the log; a slot allocated again is 0
#            in this thread and in one that lived meanwhile; a program reads its slots in the thread's block; FlsFree
#            calls the callback with each thread's value
#   loopback tests/widths.sh loopback: datagrams between a program's own sockets on 127.0.0.1, and its arguments with quotes
#            and backslashes in them, on fixtures/loopback (a program of our own, at 32 and 64 bits), strict in Node: ports
#            of the system's choice, one taken, one shared, select and WSAPoll with a datagram that comes meanwhile, one looked at,
#            an empty one, one too large, WSASendTo and WSARecvFrom with several buffers, FD_READ, an OVERLAPPED's event.
#            .github/workflows/answers-windows.yml compares the sockets' lines with Windows itself
#   streams  tests/widths.sh streams: connections (TCP) between a program's own sockets, on fixtures/streams (a program of our own,
#            at 32 and 64 bits), strict in Node: connect, accept, send and recv in parts and waited for, a side shut down, closed or
#            broken off, one nobody listens for, select, WSAPoll and the events of each, IPv6; a receive of datagrams that waits;
#            getaddrinfo of what needs no server, addresses as text and back. expected.txt is Windows 11's
#   pointer  tests/pointer.sh: when and where the page draws the mouse pointer for a 32-bit Windows program, on fixtures/pointer (a
#            program of our own), strict in Node: SetCursor, ShowCursor, SetCursorPos, ClipCursor, blank and destroyed cursors, a window with a frame,
#            four motions of the mouse, a cursor hidden as WM_SETCURSOR asks; each place as the runtime tells it the page
#   regions  tests/widths.sh regions: what VirtualAlloc and VirtualFree refuse, on fixtures/regions (a program of our own, at 32
#            and 64 bits), strict in Node: a place reserved twice, a release with a size or by an address inside, a decommit
#            past a region's end or where none is; what is refused leaves the bytes as they were
#   ioport   tests/ioport.sh: I/O completion ports, on fixtures/ioport (a program of our own, at 32 and 64 bits), strict in
#            Node on the host's clock and a virtual one: packets posted, packets of reads and writes on several files, none
#            for a read that fails or asks for none, GetQueuedCompletionStatusEx's array, time-outs, 2,000 packets for four
#            threads, a port closed while two threads wait, QueueUserWorkItem. Each run prints fixtures/ioport/expected.txt
#   polls    tests/polls.sh: loops that wait for another thread by reading memory and nothing else (rt/cpu.h REREAD), on
#            fixtures/polls (a program of our own, at 32 and 64 bits), strict in Node on the host's clock and a
#            virtual one: two threads hand a number back and forth 2,000 times in each of three such loops, one with
#            `pause`. A run that takes 15 s has a loop that waits for ever, and fails
#   memory64 tests/memory64/run.sh: guest memory past 4 GiB (docs/memory.md): lifted code alone at 5 GiB, then
#            fixtures/memory64 built as wasm64 (tools/build-app.sh WIDTH=wasm64), in Node, at 3.9 to 12 GiB touched
#            sparsely: what it prints must be what it prints under Wine (fixtures/memory64/expected.txt). Skipped
#            without the wasm64 C library (tools/setup-toolchain.sh wasm64). Not a default step
#   seh32    fixtures/seh32 on the runtime's own msvcrt.dll: seh.exe (the fs:[0] chain by hand, a raise inside a
#            handler, __try with __except and __finally through _except_handler3, setjmp and longjmp) and eh.exe (C++
#            exceptions with the MSVC ABI through __CxxFrameHandler3: by value, by reference, base classes, throw;,
#            destructors over several frames, in a catch block, through qsort, std::exception, a thread), built by
#            clang for i686-pc-windows-msvc; what they print must be fixtures/seh32/expected-*.txt, which is what
#            the same exe files print on Windows (.github/workflows/seh32-windows.yml runs them there); then the
#            ways to end (no handler, an uncaught C++ exception) must say what was raised
#   seh32dll the same two programs importing Microsoft's msvcr110.dll, which is lifted beside them: its
#            _except_handler3, __CxxFrameHandler3, _CxxThrowException, _setjmp3 and longjmp run as lifted code over
#            the runtime's RaiseException and RtlUnwind, and must print the same; and eh.exe catches what
#            msvcp110.dll's code throws. Skipped without the two DLLs in VC110 (default ~/games/vc110,
#            then, in WSL, Windows' own SysWOW64)
#   launcher launcher/shell/test/smoke.mjs: PISCO Play (Electron) in a window, under Xvfb with metacity when there is no
#            screen: the window from a pisco:// link, isolation and WebGPU, a second instance's link, Doom's first
#            frame (the official image, pulled), the server it starts stopped on quit. Skipped without
#            launcher/shell/node_modules (npm ci there). Not a default step
# Default (no step named): the steps in `default` below, the one list of them. Needs tools/setup-toolchain.sh to have run.
# tests/run.sh part <n>: the n-th part of them, in the same order. CI runs the parts side by side (.github/workflows/parts.yml).
#   A part begins at a step of `cuts` and goes to the next, so a step added to `default` is in one part by itself. A part
#   without `build` first makes what `build` makes (its unit tests aside). tests/run.sh parts: each part's steps, a line each
# Exit status 1 if a step fails.
set -uo pipefail
default="guard steps gates build layout gen pagebuild spec store steam steam64 bigapp bigfile servecache pagereads stops debugrun debugsend debugkit debugpage node bench loops order insn insn32 insnseq insnseq32 cost rv64insn a64insn a64svc a64bench a64calls a64a2w a64hyb a64live a64hle a64flags a64fma a64xregs a64ic calls memgrow win32 win32api desktop32 pointer win32sdl win64 win64api unreal64 win64libs longjmp64 vfs seh32 seh32dll ucrt wasapi sdl64 xaudio2 winaudio xaudio27 dsound3d ring soundreturn rawinput smallcalls codepages steer chromeends clockthreads threadsend waits apcs slots heaps loopback streams regions ioport polls dos dos16 atari2600 atari800xl linux dotnet avx ffp glffp glarb glglsl32 opengl glglsl64 opengl64 fna3d sm dxbcdiff gdi d3dreflect changelog spirv spirvinline copied dxil dxil-wasm shadow sent explicit folded d3d11many d3d11pools gpureplay drawcost d3d11cbs d3d11formats longestframe poolfirst oneprocessor vsync9 window9 d3d11draws d3d11drawsgfx pipelines explicitdraws viewformats refresh uploads answer-blocks badgroup d3d11pipes d3d11pipesgfx d3d11queries d3d11queriesgfx devicelostgfx d3d11times d3d11timesgfx d3d11typed d3d11numbers d3d11points d3d11layers d3d11geometry d3d11writes d3d11targetless d3d11alike d3d11copies d3d12 uavclear viewplaces d3d11early d3d11views d3d11typedgfx d3d11numbersgfx d3d11pointsgfx d3d11layersgfx d3d11geometrygfx d3d11writesgfx d3d11targetlessgfx d3d11alikegfx d3d11copiesgfx d3d12gfx d3d11earlygfx d3d11viewsgfx floatscangfx uploadsgfx vulkan picture d3d9pixels ddraw belowroot filewaits userfolders userfoldersgfx registrykept registrykeptgfx"
# where CI's parts 2, 3 and 4 begin: 14 to 18 minutes each, by the steps' medians of eight runs (2026-12-27). A step may stand behind a cut from
# the one that made its fixture, or from a `...gfx` step's twin in Node: each makes what is missing
cuts="insnseq waits d3d11queries"
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"; mkdir -p out
# macOS has no timeout (GNU coreutils'): the same with perl's alarm, for the steps and the scripts they start
if ! command -v timeout > /dev/null; then timeout() { local s=${1%s}; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$s" "$@"; }; export -f timeout; fi
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CXX=$MINGW/bin/x86_64-w64-mingw32-clang++
R=target/x86_64-pc-windows-msvc/release
MUSL=${MUSL:-$HOME/tools/musl-1.2.5}
fail=0
. tests/step.sh   # step, can, part_of
case ${1:-} in
  parts) n=1; for s in "" $cuts; do p=$(part_of $n "$default" "$cuts") || { echo "$p"; exit 1; }; echo "$n $p"; n=$((n + 1)); done; exit 0 ;;
  part) p=$(part_of "${2:-}" "$default" "$cuts") || { echo "part ${2:-}: $p"; exit 1; }; set -- $p ;;
  *) p= ;;
esac
dllfixture() { # compiler, folder: fixtures/dll's exe, the DLL it ships, a plugin it loads itself, a DLL only the plugin imports, one linked with --delayload
  mkdir -p "$2"
  "$1" -O2 -static -shared fixtures/dll/lib.cpp -o "$2/gamelib.dll" -Wl,--out-implib,"$2/libgamelib.a" || return 1
  "$1" -O2 -static -shared fixtures/dll/helper.cpp -o "$2/helper.dll" -Wl,--out-implib,"$2/libhelper.a" || return 1
  "$1" -O2 -static -shared fixtures/dll/plugin.cpp -o "$2/plugin.dll" -L"$2" -lhelper || return 1
  "$1" -O2 -static -shared fixtures/dll/later.cpp -o "$2/later.dll" -Wl,--out-implib,"$2/liblater.a" || return 1
  "$1" -O2 -static fixtures/dll/main.cpp -o "$2/title.exe" -L"$2" -lgamelib -llater -ldelayimp -Wl,--delayload=later.dll || return 1
}
build() {
  cargo build -q --release -p pisco-lifter -p pisco-shaders -p pisco || return 1
  [ -n "${BUILD_ONLY:-}" ] || cargo test -q --release -p pisco -p pisco-lifter > out/test-pisco-unit.log 2>&1 || { tail -20 out/test-pisco-unit.log; return 1; }   # their own (the zip reader; what the lifter reads as code)
  for t in hello threads bench bench-native; do (cd "fixtures/$t" && cargo build -q --release) || return 1; done
  # one C++ runtime inside each image (-static): nothing but the app's own DLL is shipped beside it
  "$CXX" -O2 -static fixtures/cxx/eh.cpp -o fixtures/cxx/eh.exe || return 1
  dllfixture "$CXX" fixtures/dll/game || return 1
  (cd fixtures/hello && cargo build -q --release --target i686-pc-windows-msvc) || return 1
  # the exe and its DLL again as 32-bit programs (several 32-bit images lifted together)
  local CXX32=$MINGW/bin/i686-w64-mingw32-clang++
  dllfixture "$CXX32" fixtures/dll/game32 || return 1
  mkdir -p out/cxx32; "$CXX32" -O2 -static fixtures/cxx/eh.cpp -o out/cxx32/eh.exe || return 1   # (C++ exceptions with DWARF unwinding)
  fixtures/x87/build.sh out/x87 > /dev/null || return 1
  fixtures/crt32/build.sh out/crt32 > /dev/null || return 1
  fixtures/switch32/build.sh out/switch32 > /dev/null || return 1   # forms of a switch, by hand, with no relocations
  fixtures/mmx/build.sh out/mmx > /dev/null || return 1
  fixtures/crt64/build.sh out/crt64 > /dev/null || return 1
  fixtures/switch/build.sh > /dev/null || return 1   # MSVC's forms of a switch, by hand (tests/regress.sh runs it)
  # the MSVC-ABI exceptions app, when clang-cl is there (tests/gfx/st.sh runs it)
  local msvc=""; if command -v clang-cl > /dev/null && command -v lld-link > /dev/null; then fixtures/msvc/build.sh || return 1; msvc=", msvc's eh"; fi
  echo "built hello threads bench cxx dll switch crt64$msvc, and hello, dll, x87 and crt32 as 32-bit programs"
}
guard() { # the check's own cases, then the check on this checkout (and the commits since GUARD_BASE)
  local ok=0
  node tests/guard.mjs || ok=1
  node tools/guard.mjs --personal || ok=1
  return $ok
}
win64() {
  tools/build-app.sh out/crt64/crt64.exe out/crt64/wasm > out/crt64.build.log 2>&1 || { echo "crt64: build failed (out/crt64.build.log)"; return 1; }
  SW_STRICT=1 node web/run-node.mjs out/crt64/wasm/app.wasm out/crt64/crt64.exe > out/crt64/got.txt 2>&1
  if cmp -s out/crt64/got.txt fixtures/crt64/expected.txt; then echo "crt64: $(wc -l < fixtures/crt64/expected.txt) lines (msvcrt.dll's printf family, qsort and _fstat64) equal expected.txt (Wine's, but for the last two)"
  else echo "crt64: differs from expected.txt (< ours, > expected):"; diff -a out/crt64/got.txt fixtures/crt64/expected.txt | head -12; return 1; fi
}
d3dreflect() { # rt/windows-x64/dxbc_reflect.h built natively (tests/d3dreflect.c); ezEngine's cached shaders when the zip is there
  local out=out/d3dreflect zip=${EZ_ZIP:-$HOME/games/ezEngine.Release.26.9.0.zip}; mkdir -p "$out"
  local cache=$out/ez/ezEngine.Release.26.9.0/Output/ShaderCache/DX11_SM50
  "${HOSTCC:-cc}" -O1 -Wall -Wextra -Werror -o "$out/d3dreflect" tests/d3dreflect.c || return 1
  if [ ! -f "$zip" ]; then "$out/d3dreflect" || return 1; echo "no ezEngine release at EZ_ZIP=$zip: its shaders not checked"; return 0; fi
  [ -d "$cache" ] || unzip -q -o "$zip" 'ezEngine.Release.26.9.0/Output/ShaderCache/DX11_SM50/*.ezShaderStage' -d "$out/ez" || return 1
  "$out/d3dreflect" "$cache"/*.ezShaderStage
}
win32() {
  local ok=0 exe=fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe out pass
  tools/build-app.sh "$exe" out/hello32 > out/hello32.build.log 2>&1 || { echo "hello32: build failed (out/hello32.build.log)"; return 1; }
  out=$(SW_STRICT=1 node web/run-node.mjs out/hello32/app.wasm "$exe" 2>&1); pass=$(grep -c '^\[PASS\]' <<<"$out")
  echo "hello32: $pass passed, $(grep -c '^\[FAIL\]' <<<"$out") failed"; [ "$pass" = 7 ] || { tail -3 <<<"$out"; ok=1; }
  tools/build-app.sh out/x87/x87.exe out/x87/wasm > out/x87.build.log 2>&1 || { echo "x87: build failed (out/x87.build.log)"; return 1; }
  SW_STRICT=1 node web/run-node.mjs out/x87/wasm/app.wasm out/x87/x87.exe > out/x87/got.txt 2>&1
  if cmp -s out/x87/got.txt fixtures/x87/expected.txt; then echo "x87: $(wc -l < fixtures/x87/expected.txt) lines equal what it prints under Wine"
  else echo "x87: differs from what it prints under Wine (< ours, > Wine):"; diff out/x87/got.txt fixtures/x87/expected.txt | head -12; ok=1; fi
  # the 32-bit exe and its DLL, the last check a C++ exception thrown in the DLL and caught in the exe: llvm-mingw's
  # DWARF unwinder (libunwind, linked into each image) runs as lifted code and jumps to the landing pad, which the
  # lifter found in .eh_frame (crates/lifter/src/eh32.rs). Then fixtures/cxx as a 32-bit program, the same way
  LOAD="fixtures/dll/game32/plugin.dll=plugin.dll fixtures/dll/game32/later.dll=later.dll" tools/build-app.sh fixtures/dll/game32/title.exe out/dll32 > out/dll32.build.log 2>&1 || { echo "dll32: build failed (out/dll32.build.log)"; return 1; }
  out=$(SW_STRICT=1 timeout 120 node web/run-node.mjs out/dll32/app.wasm fixtures/dll/game32/title.exe 2>&1); pass=$(grep -c '^\[PASS\]' <<<"$out")
  # (a call or a thunk's jump through a slot bound to the DLL names its function: gamelib's six, and the plugin's one)
  local named; named=$(cat out/dll32/app*.c | grep -o 'f_[0-9a-f]*(c);\(return;\)\?}\?\(else \)\?rt_call(c,t)' | wc -l | tr -d ' ')
  echo "dll32: $pass passed (slots the app changes, ordinals, a plugin freed and loaded again, --delayload), $named calls through a slot name the DLL's function; the last an exception thrown in the DLL and caught in the exe (DWARF unwinding)"
  { [ "$pass" = 21 ] && [ "$named" -ge 10 ]; } || { tail -3 <<<"$out"; ok=1; }
  tools/build-app.sh out/cxx32/eh.exe out/cxx32/wasm > out/cxx32.build.log 2>&1 || { echo "cxx32: build failed (out/cxx32.build.log)"; return 1; }
  out=$(SW_STRICT=1 timeout 120 node web/run-node.mjs out/cxx32/wasm/app.wasm out/cxx32/eh.exe 2>&1); pass=$(grep -c '^\[PASS\]' <<<"$out")
  echo "cxx32: $pass passed (C++ exceptions of a 32-bit llvm-mingw program)"; [ "$pass" = 7 ] || { tail -3 <<<"$out"; ok=1; }
  tools/build-app.sh out/mmx/mmx.exe out/mmx/wasm > out/mmx.build.log 2>&1 || { echo "mmx: build failed (out/mmx.build.log)"; return 1; }
  SW_STRICT=1 node web/run-node.mjs out/mmx/wasm/app.wasm out/mmx/mmx.exe > out/mmx/got.txt 2>&1
  if cmp -s out/mmx/got.txt fixtures/mmx/expected.txt; then echo "mmx: $(wc -l < fixtures/mmx/expected.txt) lines (MMX, and SSE and SSSE3 on MMX registers) equal what it prints under Wine and on a real CPU"
  else echo "mmx: differs from what it prints under Wine and on a real CPU (< ours, > theirs):"; diff out/mmx/got.txt fixtures/mmx/expected.txt | head -12; ok=1; fi
  tools/build-app.sh out/crt32/crt32.exe out/crt32/wasm > out/crt32.build.log 2>&1 || { echo "crt32: build failed (out/crt32.build.log)"; return 1; }
  SW_STRICT=1 node web/run-node.mjs out/crt32/wasm/app.wasm out/crt32/crt32.exe > out/crt32/got.txt 2>&1
  rm -rf out/switch32/wasm; tools/build-app.sh out/switch32/switch32.exe out/switch32/wasm > out/switch32.build.log 2>&1 || { echo "switch32: build failed (out/switch32.build.log)"; return 1; }
  SW_STRICT=1 node web/run-node.mjs out/switch32/wasm/app.wasm out/switch32/switch32.exe > out/switch32/got.txt 2>&1
  if cmp -s out/switch32/got.txt fixtures/switch32/expected.txt; then echo "switch32: $(wc -l < fixtures/switch32/expected.txt) forms of a switch go to every case"
  else echo "switch32: a case is missing (< ours, > wanted):"; diff out/switch32/got.txt fixtures/switch32/expected.txt | head -12; ok=1; fi
  if cmp -s out/crt32/got.txt fixtures/crt32/expected.txt; then echo "crt32: $(wc -l < fixtures/crt32/expected.txt) lines (msvcrt.dll maths and printf, SList) equal what it prints under Wine"
  else echo "crt32: differs from what it prints under Wine (< ours, > Wine):"; diff out/crt32/got.txt fixtures/crt32/expected.txt | head -12; ok=1; fi
  return $ok
}
calls() { # fixtures/calls in both widths: the table of targets under four threads, then a wrong pointer of each kind
  local d=out/calls w b exe got bad ok=0; mkdir -p $d
  for w in x86_64 i686; do
    b=windows-x64; [ $w = i686 ] && b=windows-x86; exe=$d/calls-$w.exe
    "$MINGW/bin/$w-w64-mingw32-clang++" -O2 -std=c++17 -static fixtures/calls/calls.cpp -o $exe || return 1
    BASE=$b tools/build-app.sh $exe $d/$w > $d/$w.build.log 2>&1 || { echo "calls: $w build failed ($d/$w.build.log)"; return 1; }
    got=$(SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$w/app.wasm $exe 2>&1); [ "$(grep -c '^\[PASS\]' <<<"$got")" = 2 ] || { echo "$w:"; tail -3 <<<"$got"; ok=1; }
    for bad in null inside data $([ $w = x86_64 ] && echo high); do   # (high: the right address and 4 GiB)
      got=$(SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$w/app.wasm $exe $bad 2>&1) && ok=1
      { grep -q 'indirect call or jump to 0x[0-9a-f]*, which is no lifted function' <<<"$got" && ! grep -q '^\[FAIL\]' <<<"$got"; } || { echo "$w $bad: not refused:"; tail -3 <<<"$got"; ok=1; }
    done
  done
  [ $ok = 0 ] && echo "calls: 64-bit and 32-bit: 10 million calls to 3,000 functions, each the right one, with four threads; a null pointer, one inside a function, one to data and (64-bit) one 4 GiB too high are said as no lifted function"
  return $ok
}
dinput64() { # fixtures/dinput64: DirectInput 8's keyboard and mouse as a 64-bit program sees them, against real Windows' output
  local d=out/dinput64 got; MINGW="$MINGW" fixtures/dinput64/build.sh $d > /dev/null || return 1
  BASE=windows-x64 tools/build-app.sh $d/dinput64.exe $d/app > $d/build.log 2>&1 || { echo "dinput64: build failed ($d/build.log)"; return 1; }
  got=$(SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app/app.wasm $d/dinput64.exe 2>/dev/null | tr -d '\r')
  diff <(tr -d '\r' < fixtures/dinput64/expected.txt) <(echo "$got") > $d/diff.txt || { echo "dinput64: prints otherwise than Windows ($d/diff.txt): $(head -4 $d/diff.txt | tr '\n' ' ')"; return 1; }
  echo "dinput64: $(wc -l < fixtures/dinput64/expected.txt) lines as on Windows 11"
}
order() { # fixtures/order: what the lifter says of the list, two runs with it, one without
  local d=out/order got said plain k n; mkdir -p $d
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall fixtures/order/order.c fixtures/order/listed.s -o $d/order.exe || return 1
  BASE=windows-x64 tools/build-app.sh $d/order.exe $d/app > $d/build.log 2>&1 || { echo "order: build failed ($d/build.log)"; return 1; }
  said=$(grep -o "[0-9]* instructions whose order.*" $d/build.log)
  [ "$said" = "22 instructions whose order other threads rely on (the images' volatile metadata): 14 atomic loads and stores, 6 between fences" ] || { echo "order: the lifter says: ${said:-nothing of a list}"; return 1; }
  for _ in 1 2; do
    got=$(SW_STRICT=1 timeout 300 node web/run-node.mjs $d/app/app.wasm $d/order.exe 2>&1 | tr -d '\r')
    [ "$got" = "$(tr -d '\r' < fixtures/order/expected.txt)" ] || { echo "order: prints otherwise than fixtures/order/expected.txt: $(head -3 <<<"$got" | tr '\n' ' ')"; return 1; }
  done
  plain=$(SW_STRICT=1 timeout 300 node web/run-node.mjs $d/app/app.wasm $d/order.exe plain 2>&1 | grep -o "older than the flag.*")
  # the same program with its instructions marked by a prefix in place of the list
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall fixtures/order/order.c fixtures/order/marked.s -o $d/marked.exe || return 1
  BASE=windows-x64 tools/build-app.sh $d/marked.exe $d/marked > $d/marked.log 2>&1 || { echo "order: build failed ($d/marked.log)"; return 1; }
  grep -q "^10 movs with a DS prefix: atomic loads and stores" $d/marked.log || { echo "order: the lifter says of marked.s: $(grep 'DS prefix' $d/marked.log || echo nothing)"; return 1; }
  got=$(SW_STRICT=1 timeout 300 node web/run-node.mjs $d/marked/app.wasm $d/marked.exe 2>&1 | tr -d '\r')
  [ "$got" = "$(tr -d '\r' < fixtures/order/expected-marked.txt)" ] || { echo "order: marked.s prints otherwise than fixtures/order/expected-marked.txt: $(head -3 <<<"$got" | tr '\n' ' ')"; return 1; }
  # a recipe's cpu.ordered: the lifter writes it in each file it makes, and the compiler then keeps a store that a later one covers
  target/release/lifter $d/order.exe $d/ordered.c --ordered > /dev/null 2>&1; grep -q '^#define ORDERED_CODE 1' $d/ordered.c || { echo "order: --ordered is not in the lifted C"; return 1; }
  printf '#include "cpu.h"\nvoid f(u64 a) { M32(a) = 1; M32(a + 64) = 2; M32(a) = 3; }\n' > $d/stores.c
  for k in 2: 3:-DORDERED_CODE; do
    n=$("${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}/bin/clang" --target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -O2 -mllvm -wasm-enable-sjlj -Wno-everything -DLIFTED_CODE -DGUEST_BITS=64 ${k#*:} -Irt -S $d/stores.c -o - | grep -c 'i32.store')
    [ "$n" = "${k%:*}" ] || { echo "order: $n stores where ${k%:*} are to be (${k#*:})"; return 1; }
  done
  echo "order: 22 listed instructions, 8,192,000 places twice: never older than the flag; without the list ${plain#older than the flag }"
}
memgrow() { # fixtures/memgrow, several times: what it looks for depends on when the threads meet
  local d=out/memgrow k w a got ok=0 kinds="windows-x64:x86_64:wasm32 windows-x86:i686:wasm32"; mkdir -p $d
  [ -d "${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34.1}" ] && kinds="$kinds windows-x64:x86_64:wasm64"
  for k in $kinds; do
    w=${k##*:}; a=${k#*:}; a=${a%:*}
    "$MINGW/bin/$a-w64-mingw32-clang" -O1 -Wall $([ $a = i686 ] && echo -Wl,--large-address-aware) fixtures/memgrow/memgrow.c -o $d/$a.exe || return 1   # (32 bits: above 2 GiB in all)
    BASE=${k%%:*} WIDTH=$w tools/build-app.sh $d/$a.exe $d/$a-$w > $d/$a-$w.build.log 2>&1 || { echo "memgrow: $a $w build failed ($d/$a-$w.build.log)"; return 1; }
    for i in 1 2 3; do
      got=$(SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$a-$w/app.wasm $d/$a.exe 2>&1) || { ok=1; echo "memgrow: $a $w failed: $(head -3 <<<"$got" | tr '\n' ' ')"; }
    done
  done
  local last said="" n way late runs
  last=$(tail -1 <<<"$got")
  # fixtures/memgrow/note.c: a thread whose note of the memory's size is old. `blocks` must never trap, and `full` must
  # get the memory's last pages; of the others it is said how often they trap (what the runtime does not cover, docs/memory.md)
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall fixtures/memgrow/note.c -o $d/note.exe || return 1
  for w in wasm32 wasm64; do
    [ $w = wasm32 ] || [ -d "${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34.1}" ] || continue
    # (with the reserve of before, 32 MiB certain, which these cases pass: the real one would hide what they look for;
    # `full` with the real one)
    OPT="-O2 -DRESERVE_MIB=64" BASE=windows-x64 WIDTH=$w tools/build-app.sh $d/note.exe $d/note-$w > $d/note-$w.build.log 2>&1 && BASE=windows-x64 WIDTH=$w tools/build-app.sh $d/note.exe $d/note-$w-full >> $d/note-$w.build.log 2>&1 || { echo "memgrow: note $w build failed ($d/note-$w.build.log)"; return 1; }
    said="$said; $w:"
    for way in blocks full stos add memset store; do
      n=0; late=0; runs=5; [ $way = full ] && runs=1; [ $way = blocks ] && runs=40   # (without what it checks, 15 of 40 trapped on CI's machine)
      for i in $(seq $runs); do
        got=$(SW_STRICT=1 timeout 120 node web/run-node.mjs $d/note-$w$([ $way = full ] && echo -full)/app.wasm $d/note.exe $way 2>&1) && continue
        case $got in
          *"memory access out of bounds"*) n=$((n + 1)); echo "note $w $way, run $i: $(head -3 <<<"$got" | tr '\n' ' ' | cut -c1-300)" ;;
          *"came too late"*) late=$((late + 1)) ;;
          *) ok=1; echo "memgrow: note $w $way failed: $(head -3 <<<"$got" | tr '\n' ' ')" ;;
        esac
      done
      said="$said $way $n of $runs$([ $late = 0 ] || echo " ($late too late)")"
      case $way in blocks|full) [ $n = 0 ] || ok=1 ;; esac
    done
  done
  echo "memgrow: 64-bit and 32-bit, three runs each: $last; an old note of the memory's size and a small reserve, runs that trapped$said"
  return $ok
}
desktop32() {
  local d=out/desktop32
  fixtures/desktop32/build.sh $d > /dev/null || { echo "desktop32: does not compile"; return 1; }
  RECIPE=fixtures/desktop32/recipe.toml tools/build-app.sh $d/desktop32.exe $d/wasm > out/desktop32.build.log 2>&1 || { echo "desktop32: build failed (out/desktop32.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/desktop32.exe 2> $d/err.txt | tr -d '\r' > $d/got.txt; local rc=${PIPESTATUS[0]}
  [ $rc = 0 ] || { echo "desktop32: exit code $rc ($d/err.txt)"; tail -4 $d/err.txt | cut -c1-300; return 1; }
  if cmp -s $d/got.txt fixtures/desktop32/expected.txt; then echo "desktop32: $(wc -l < fixtures/desktop32/expected.txt) lines as expected (the monitor, the keyboard's layout, pixels, messages, devices, XInput 1.3)"
  else echo "desktop32: differs from fixtures/desktop32/expected.txt (< ours, > expected; $d/err.txt):"; diff $d/got.txt fixtures/desktop32/expected.txt | head -12; return 1; fi
  tests/gfx/desktop32-pad.sh
}
win32api() {
  local d=out/win32api
  local -x SW_TZ=   # (its times are UTC's, whatever this computer's zone is)
  fixtures/win32api/build.sh $d > /dev/null || { echo "win32api: does not compile"; return 1; }
  RECIPE=fixtures/win32api/recipe.toml tools/build-app.sh $d/win32api.exe $d/wasm > out/win32api.build.log 2>&1 || { echo "win32api: build failed (out/win32api.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/win32api.exe > $d/got.txt 2>&1
  if cmp -s $d/got.txt fixtures/win32api/expected.txt; then echo "win32api: $(wc -l < fixtures/win32api/expected.txt) lines (version, lstr*, atoms, folders, seeking, wide windows, XInput 1.3, DirectInput W and 7 and the devices they list, display modes, window stations, Local/GlobalReAlloc, registered waits and timers, event tracing, SSPI with no package, UCRT tables, Galaxy with no client) as expected"
  else echo "win32api: differs from fixtures/win32api/expected.txt (< ours, > expected):"; diff $d/got.txt fixtures/win32api/expected.txt | head -12; return 1; fi
  # the same program where the recipe's registry says Windows 7 SP1
  RECIPE=fixtures/win32api/windows7/recipe.toml tools/build-app.sh $d/win32api.exe $d/wasm7 > out/win32api7.build.log 2>&1 || { echo "win32api: build failed (out/win32api7.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm7/app.wasm $d/win32api.exe > $d/got7.txt 2>&1
  if head -16 $d/got7.txt | cmp -s - fixtures/win32api/expected-windows7.txt; then echo "win32api: with a registry that says Windows 7 SP1 and four processors, the version functions say 6.1.7601 and the system's say four"
  else echo "win32api: its version lines differ from fixtures/win32api/expected-windows7.txt (< ours, > expected):"; head -16 $d/got7.txt | diff - fixtures/win32api/expected-windows7.txt | head -12; return 1; fi
  # and its display is 1280x720: user32 lists the modes that fit it, and its own size
  if grep -qx 'EnumDisplaySettingsA: the widest mode 1280x720, of other than 32 bits 0; the one after the last 0' $d/got7.txt; then echo "win32api: on a display of 1280x720 no mode is wider"
  else echo "win32api: on a display of 1280x720:"; grep 'the widest mode' $d/got7.txt; return 1; fi
  # the same program marked large-address-aware: its regions go above 2 GiB
  RECIPE=fixtures/win32api/recipe.toml tools/build-app.sh $d/win32api-laa.exe $d/wasm-laa > out/win32api-laa.build.log 2>&1 || { echo "win32api: build failed (out/win32api-laa.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm-laa/app.wasm $d/win32api-laa.exe > $d/got-laa.txt 2>&1
  if grep -qx 'VirtualAlloc, 512 MiB reserved at a time: four or more 1, one of them above 2 GiB 1' $d/got-laa.txt && [ "$(diff $d/got.txt $d/got-laa.txt | grep -c '^[<>]')" = 2 ]; then echo "win32api: marked large-address-aware, it is given regions above 2 GiB, and nothing else differs"
  else echo "win32api: marked large-address-aware (< as it is, > marked):"; diff $d/got.txt $d/got-laa.txt | head -12; return 1; fi
  # what SDL 2's start calls, against Wine
  BASE=windows-x86 tools/build-app.sh $d/sdl.exe $d/sdl > out/win32api-sdl.build.log 2>&1 || { echo "win32api: build failed (out/win32api-sdl.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/sdl/app.wasm $d/sdl.exe > $d/got-sdl.txt 2>&1
  if cmp -s $d/got-sdl.txt fixtures/win32api/expected-sdl.txt; then echo "win32api: $(wc -l < fixtures/win32api/expected-sdl.txt) lines of what SDL 2 calls (display modes, keys as characters, bitmaps, a text measured, Winsock 1's hook) equal what it prints under Wine"
  else echo "win32api: sdl.exe differs from what it prints under Wine (< ours, > Wine):"; diff $d/got-sdl.txt fixtures/win32api/expected-sdl.txt | head -12; return 1; fi
  # a program linked high (0x10900000): the addresses below its image are malloc's too (rt/process.c, sbrk)
  BASE=windows-x86 tools/build-app.sh $d/high.exe $d/high > out/win32api-high.build.log 2>&1 || { echo "win32api: build failed (out/win32api-high.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/high/app.wasm $d/high.exe > $d/got-high.txt 2>&1
  if cmp -s $d/got-high.txt fixtures/win32api/expected-high.txt; then echo "win32api: linked at 0x10900000, its regions and heap blocks lie below the image and above it, none on it, every byte right; blocks grown while other threads take some keep their sizes, as one that cannot grow does"
  else echo "win32api: linked high, differs from fixtures/win32api/expected-high.txt (< ours, > expected):"; diff $d/got-high.txt fixtures/win32api/expected-high.txt | head -12; return 1; fi
}
win32sdl() {
  local d=out/win32sdl
  fixtures/win32sdl/build.sh $d > $d.log 2>&1 || { echo "win32sdl: does not compile ($d.log)"; return 1; }
  BASE=windows-x86 tools/build-app.sh $d/win32sdl.exe $d/wasm > $d/build.log 2>&1 || { echo "win32sdl: build failed ($d/build.log)"; return 1; }
  # (its lines alone: what the runtime says is on stderr)
  SW_STRICT=1 SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/win32sdl.exe > $d/got.txt 2> $d/got.log || { echo "win32sdl: ended with $? ($d/got.log): $(tail -1 $d/got.log)"; return 1; }
  if cmp -s $d/got.txt fixtures/win32sdl/expected.txt; then echo "win32sdl: $(wc -l < fixtures/win32sdl/expected.txt | tr -d ' ') lines (display modes, icons from bits, a window's class, .ini files, SSE2 maths, a GL window that changes its size, a command line's words) as Windows documents them"
  else echo "win32sdl: differs from fixtures/win32sdl/expected.txt (< ours, > expected):"; diff $d/got.txt fixtures/win32sdl/expected.txt | head -12; return 1; fi
}
# fixtures/seh32 (exceptions of 32-bit Windows programs): seh.exe and eh.exe built for the C runtime DLL $2, lifted
# in $1 (with the DLLs put there, if any) and run; what they print must be expected-*.txt, and each way to end must
# say what was raised
seh32_run() {
  local d=$1 crt=$2 ok=0 e m want out
  fixtures/seh32/build.sh "$d" "$crt" > /dev/null || { echo "seh32: does not compile"; return 1; }
  for e in seh eh; do
    BASE=windows-x86 tools/build-app.sh "$d/$e.exe" "$d/$e" > "$d/$e.build.log" 2>&1 || { echo "$e.exe: build failed ($d/$e.build.log)"; return 1; }
    SW_STRICT=1 timeout 300 node web/run-node.mjs "$d/$e/app.wasm" "$d/$e.exe" 2>&1 | tr -d '\r' > "$d/$e.got.txt"
    if cmp -s "$d/$e.got.txt" "fixtures/seh32/expected-$e.txt"; then echo "$e.exe with $crt: $(wc -l < "fixtures/seh32/expected-$e.txt" | tr -d ' ') lines equal fixtures/seh32/expected-$e.txt"
    else echo "$e.exe with $crt: differs from fixtures/seh32/expected-$e.txt (< ours, > expected):"; diff "$d/$e.got.txt" "fixtures/seh32/expected-$e.txt" | head -12; ok=1; fi
  done
  while IFS='|' read -r e m want; do
    out=$(SW_STRICT=1 timeout 120 node web/run-node.mjs "$d/$e/app.wasm" "$d/$e.exe" "$m" 2>&1 | tr -d '\r')
    if grep -qF "$want" <<<"$out" && ! grep -q 'not reached' <<<"$out"; then :; else echo "$e.exe $m with $crt: no \"$want\" in:"; tail -4 <<<"$out"; ok=1; fi
  done <<'ENDS'
seh|unhandled|unhandled exception 0xe0000042 at 0x
seh|filter|the raise returned
seh|noncontinuable|a handler continued the noncontinuable exception 0xe0000044
eh|unhandled|unhandled C++ exception (.?AUValue@@) thrown at 0x
eh|rethrow|unhandled C++ `throw;` with no exception being handled
ENDS
  [ $ok = 0 ] && echo "the 5 ways to end (no handler, a top filter that continues, a noncontinuable exception continued, an uncaught C++ exception, a rethrow with nothing thrown) say what was raised"
  return $ok
}
seh32() { seh32_run out/seh32 msvcrt.dll; }
seh32dll() { # the same programs importing Microsoft's msvcr110.dll, lifted beside them with msvcp110.dll ($VC110: never in the repository)
  local d=out/seh32dll out; mkdir -p $d; cp "$VC110/msvcr110.dll" "$VC110/msvcp110.dll" $d/ || return 1
  seh32_run $d msvcr110.dll || return 1
  out=$(SW_STRICT=1 timeout 120 node web/run-node.mjs $d/eh/app.wasm $d/eh.exe library 2>&1 | tr -d '\r')
  if [ "$out" = "$(cat fixtures/seh32/expected-library.txt)" ]; then echo "eh.exe library: what msvcp110.dll's code throws is caught in the program"
  else echo "eh.exe library: differs from fixtures/seh32/expected-library.txt:"; tail -6 <<<"$out"; return 1; fi
}
unreal64() {
  local d=out/unreal64 part clock n=0
  fixtures/unreal64/build.sh $d > /dev/null || { echo "unreal64: does not compile"; return 1; }
  BASE=windows-x64 tools/build-app.sh $d/unreal64.exe $d/wasm > out/unreal64.build.log 2>&1 || { echo "unreal64: build failed (out/unreal64.build.log)"; return 1; }
  for part in $(sed -n 's/^PART(\(.*\))$/\1/p' fixtures/unreal64/parts.h); do
    # (and in a zone with summer time: the C runtime's zone is the system's there too)
    for run in " " "16667 " " CET-1CEST,M3.5.0,M10.5.0/3"; do
      local clock=${run%% *} zone=${run#* }
      # (the log's lines of what is not done here are not the program's)
      SW_TZ=$zone SW_CLOCK=$clock SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/unreal64.exe $part 2>&1 | grep -v '^pisco: \(gdi32\|user32\|shell32\|kernel32\): ' > $d/got-$part.txt
      if ! cmp -s $d/got-$part.txt fixtures/unreal64/expected-$part.txt; then echo "unreal64 $part${clock:+, on the virtual clock}${zone:+, in $zone}: differs from fixtures/unreal64/expected-$part.txt (< ours, > expected):"; diff $d/got-$part.txt fixtures/unreal64/expected-$part.txt | head -12; return 1; fi
    done
    n=$((n + $(wc -l < fixtures/unreal64/expected-$part.txt)))
  done
  echo "unreal64: $n lines (the C runtime, the system, a PC without a network, the first window) as documented, on both clocks and in a zone with summer time"
}
win64api() {
  local d=out/win64api
  fixtures/win64api/build.sh $d > /dev/null || { echo "win64api: does not compile"; return 1; }
  RECIPE=fixtures/win64api/recipe.toml tools/build-app.sh $d/win64api.exe $d/wasm > out/win64api.build.log 2>&1 || { echo "win64api: build failed (out/win64api.build.log)"; return 1; }
  # the version values of the base's registry, as an image of the base carries them (pisco build): the same version as the functions'
  local row major build key='HKEY_LOCAL_MACHINE\Software\Microsoft\Windows NT\CurrentVersion'
  row=$(grep -F "'HKLM\\Software\\Microsoft\\Windows NT\\CurrentVersion'" bases/windows-x64/1/base.toml)
  major=$(echo "$row" | sed -n 's/.*CurrentMajorVersionNumber = \([0-9]*\).*/\1/p'); build=$(echo "$row" | sed -n 's/.*CurrentBuildNumber = "\([0-9]*\)".*/\1/p')
  local -x SW_STRICT=1 SW_REGISTRY="$key	CurrentMajorVersionNumber	dword	$major
$key	CurrentBuildNumber	sz	$build"
  timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/win64api.exe > $d/got.txt 2>&1
  # and on the virtual clock: a thread that waits in GetMessage does not hold the others up
  SW_CLOCK=16667 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/win64api.exe > $d/got-virtual.txt 2>&1
  if ! cmp -s $d/got-virtual.txt fixtures/win64api/expected.txt; then echo "win64api: on the virtual clock differs from fixtures/win64api/expected.txt (< ours, > expected):"; diff $d/got-virtual.txt fixtures/win64api/expected.txt | head -12; return 1; fi
  if cmp -s $d/got.txt fixtures/win64api/expected.txt; then echo "win64api: $(wc -l < fixtures/win64api/expected.txt) lines (Windows 10.0.19045 everywhere it is told, random bytes, a pipe's server end, the system's other answers, the window's and the devices', what a window hears when it comes to the front, whose messages a thread gets, the names of keys, the screen as DXGI's output, a version resource through version.dll, the processors, what a program with libuv or an older one asks for, files by their names) as expected, on both clocks"
  else echo "win64api: differs from fixtures/win64api/expected.txt (< ours, > expected):"; diff $d/got.txt fixtures/win64api/expected.txt | head -12; return 1; fi
  # a method of the Network List Manager nothing answers: strict it stops the run by its name, else it is E_NOTIMPL. A class refused again is said with SW_TRACE, counted
  local n; n=$(timeout 60 node web/run-node.mjs $d/wasm/app.wasm $d/win64api.exe networks 2>&1); grep -q 'import not implemented: ole32.dll!INetworkListManager_GetNetworks ' <<<"$n" || { echo "win64api: GetNetworks does not stop a strict run by its name: $n"; return 1; }
  n=$(SW_STRICT=0 timeout 60 node web/run-node.mjs $d/wasm/app.wasm $d/win64api.exe networks 2>&1); [ "$(grep -v '^pisco: ' <<<"$n")" = "GetNetworks: 0x80004001, NULL
GetNetwork: 0x80004001, NULL
GetNetworkConnections: 0x80004001, NULL
GetNetworkConnection: 0x80004001, NULL
SetSimulatedProfileInfo: 0x80004001
ClearSimulatedProfileInfo: 0x80004001" ] || { echo "win64api: the Network List Manager's other methods, not strict, are not E_NOTIMPL with a null pointer: $n"; return 1; }
  SW_TRACE=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/win64api.exe > $d/traced.txt 2>&1
  [ "$(grep -c 'a class not registered here ({12345678-9abc-def0-0123-456789abcdef})' $d/traced.txt)" = 2 ] && grep -q '456789abcdef}), 2 times now$' $d/traced.txt || { echo "win64api: a class refused twice is not counted with SW_TRACE ($d/traced.txt)"; return 1; }
  grep -q 'the Network List Manager has no interface {0000000c-0000-0000-c000-000000000046} here' $d/traced.txt || { echo "win64api: an interface the Network List Manager refuses is not said with SW_TRACE ($d/traced.txt)"; return 1; }
  # the same program for 32 bits: the lines of functions both bases share. The rest is the 64-bit base's own, so no SW_STRICT
  BASE=windows-x86 tools/build-app.sh $d/win64api-32.exe $d/wasm-32 > out/win64api-32.build.log 2>&1 || { echo "win64api, 32 bits: build failed (out/win64api-32.build.log)"; return 1; }
  SW_STRICT=0 SW_REGISTRY= timeout 120 node web/run-node.mjs $d/wasm-32/app.wasm $d/win64api-32.exe > $d/got-32.txt 2>&1
  grep -qx 'CoCreateInstance of the Network List Manager: REGDB_E_CLASSNOTREG' $d/got-32.txt || { echo "win64api, 32 bits: Windows XP has no Network List Manager: $(grep 'Network List' $d/got-32.txt)"; return 1; }
  grep -qx 'the processors: 1 processors in 1 cores, 1 package, 1 node, 1 group; 4 caches: .*' $d/got-32.txt || { echo "win64api, 32 bits: with no recipe there is not one processor: $(grep '^the processors' $d/got-32.txt)"; return 1; }
  if grep -Fxf $d/got-32.txt fixtures/win64api/shared-32.txt | cmp -s - fixtures/win64api/shared-32.txt; then echo "win64api, 32 bits: the $(($(wc -l < fixtures/win64api/shared-32.txt))) lines of shared functions are the same"
  else echo "win64api, 32 bits: missing of fixtures/win64api/shared-32.txt:"; grep -vFxf $d/got-32.txt fixtures/win64api/shared-32.txt | head -12; return 1; fi
}
win64libs() {
  local d=out/win64libs got v
  fixtures/win64libs/build.sh $d > /dev/null || { echo "win64libs: does not compile"; return 1; }
  # each program: its recipe, its lines, and the import whose call must stop it
  for t in "galaxy|recipe.toml|galaxy64.dll!IFriends_#40|nobody signed in, a sign-in that fails once to each listener, the unauthorized error on its thread, its storage's files found again by a second run" \
           "tobii|tobii/recipe.toml|stream_engine.dll!tobii_context_create|started, no tracker found, stopped; no object of the Game Integration API; no libxess.dll for a recipe that does not name it" \
           "xess|xess/recipe.toml|libxess.dll!xessD3D12Init|the device is not supported, by the imports and by LoadLibrary" \
           "geforce|geforce/recipe.toml|gfesdk.dll!NVGSDK_Release|no GeForce Experience to connect to"; do
    local n=${t%%|*} rest=${t#*|}; local recipe=${rest%%|*}; rest=${rest#*|}; local stop=${rest%%|*} what=${rest#*|}
    RECIPE=fixtures/win64libs/$recipe tools/build-app.sh $d/$n.exe $d/$n-wasm > out/win64libs-$n.build.log 2>&1 || { echo "win64libs: $n: build failed (out/win64libs-$n.build.log)"; return 1; }
    rm -rf $d/$n-saves
    SW_SAVES=$d/$n-saves SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$n-wasm/app.wasm $d/$n.exe > $d/$n-got.txt 2>&1
    cmp -s $d/$n-got.txt fixtures/win64libs/$n.txt || { echo "win64libs: $n differs from fixtures/win64libs/$n.txt (< ours, > expected):"; diff $d/$n-got.txt fixtures/win64libs/$n.txt | head -12; return 1; }
    got=$(SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$n-wasm/app.wasm $d/$n.exe unanswered 2>&1) && { echo "win64libs: $n unanswered: the run did not stop"; return 1; }
    grep -qF "import not implemented: $stop " <<<"$got" || { echo "win64libs: $n unanswered: not stopped by name:"; tail -3 <<<"$got"; return 1; }
    if [ $n = galaxy ]; then   # its storage: a second run finds the files, which lie in the SDK's folder and nowhere else
      SW_SAVES=$d/$n-saves SW_STRICT=1 timeout 120 node web/run-node.mjs $d/$n-wasm/app.wasm $d/$n.exe again > $d/$n-again.txt 2>&1
      cmp -s $d/$n-again.txt fixtures/win64libs/$n-again.txt || { echo "win64libs: $n again differs from fixtures/win64libs/$n-again.txt (< ours, > expected):"; diff $d/$n-again.txt fixtures/win64libs/$n-again.txt | head -12; return 1; }
      got=$(cd $d/$n-saves && find . -type f | sort | tr '\n' ' '); local at='./@c/users/player/appdata/local/gog.com/galaxy/applications/12345678901234567/storage/shared/files'
      [ "$got" = "$at/kept.json $at/save.dat $at/slots/two.sav " ] || { echo "win64libs: $n: other files kept than its three: $got"; return 1; }
    fi
    echo "win64libs: $n: $(wc -l < fixtures/win64libs/$n.txt | tr -d ' ') lines ($what) as expected; a call nothing answers stops the run by its name"
  done
  # Galaxy64.dll loaded by its path, of two versions of the SDK: the interfaces are each version's own; a third stops the run with its number
  local sdk="web/run-node.mjs $d/galaxy_sdk-wasm/app.wasm $d/galaxy_sdk/galaxy_sdk.exe"
  RECIPE=fixtures/win64libs/recipe.toml tools/build-app.sh $d/galaxy_sdk/galaxy_sdk.exe $d/galaxy_sdk-wasm > out/win64libs-galaxy_sdk.build.log 2>&1 || { echo "win64libs: galaxy_sdk: build failed (out/win64libs-galaxy_sdk.build.log)"; return 1; }
  for v in 1.150 1.152.10 beside; do echo "== galaxy_sdk.exe $v"; SW_STRICT=1 timeout 120 node $sdk $v 2>&1; done > $d/galaxy_sdk-got.txt
  cmp -s $d/galaxy_sdk-got.txt fixtures/win64libs/galaxy_sdk.txt || { echo "win64libs: galaxy_sdk differs from fixtures/win64libs/galaxy_sdk.txt (< ours, > expected):"; diff $d/galaxy_sdk-got.txt fixtures/win64libs/galaxy_sdk.txt | head -12; return 1; }
  got=$(SW_STRICT=1 timeout 120 node $sdk 1.151 2>&1) && { echo "win64libs: galaxy_sdk 1.151: the run did not stop"; return 1; }
  grep -qF "the GOG Galaxy SDK 1.151.0, whose interfaces are not known here" <<<"$got" || { echo "win64libs: galaxy_sdk 1.151: not stopped with its number:"; tail -3 <<<"$got"; return 1; }
  echo "win64libs: galaxy_sdk: $(wc -l < fixtures/win64libs/galaxy_sdk.txt | tr -d ' ') lines (Galaxy64.dll loaded by its path and found beside the exe, the interfaces of SDK 1.150 and of 1.152.10 by the file's version) as expected; 1.151 stops the run by its number"
}
ucrt() {
  local d=out/ucrt
  fixtures/ucrt/build.sh $d > /dev/null || { echo "ucrt: does not compile"; return 1; }
  BASE=windows-x64 tools/build-app.sh $d/ucrt.exe $d/wasm > out/ucrt.build.log 2>&1 || { echo "ucrt: build failed (out/ucrt.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/wasm/app.wasm $d/ucrt.exe > $d/got.txt 2>&1
  if cmp -s $d/got.txt fixtures/ucrt/expected.txt; then echo "ucrt: $(wc -l < fixtures/ucrt/expected.txt) lines (file names, wide streams, time names and strftime) equal what it prints under Wine"
  else echo "ucrt: differs from what it prints under Wine (< ours, > Wine):"; diff $d/got.txt fixtures/ucrt/expected.txt | head -12; return 1; fi
  # start.exe: what a 2016 game's start needed, against the documentation (checked by hand)
  BASE=windows-x64 tools/build-app.sh $d/start.exe $d/start-wasm > out/ucrt-start.build.log 2>&1 || { echo "ucrt start: build failed (out/ucrt-start.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/start-wasm/app.wasm $d/start.exe > $d/start-got.txt 2>&1
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/start-wasm/app.wasm $d/start.exe assert > $d/assert.txt 2>&1   # (it ends with an error)
  grep -q 'assertion failed: lives == 9 (cat.c:42)' $d/assert.txt || { echo "ucrt start: a failed assertion does not end it with its text"; return 1; }
  if cmp -s $d/start-got.txt fixtures/ucrt/start.txt; then echo "ucrt start: $(wc -l < fixtures/ucrt/start.txt) lines (_dup2, freopen, _sprintf_p, swscanf, numbers as text, strtok_s, _beginthread, terminate) as documented"
  else echo "ucrt start: differs from fixtures/ucrt/start.txt (< ours, > expected):"; diff $d/start-got.txt fixtures/ucrt/start.txt | head -12; return 1; fi
  # the same program for 32 bits: the same lines, but _isatty's, which sets no errno there
  BASE=windows-x86 tools/build-app.sh $d/start32.exe $d/start32-wasm > out/ucrt-start32.build.log 2>&1 || { echo "ucrt start, 32 bits: build failed (out/ucrt-start32.build.log)"; return 1; }
  SW_STRICT=1 timeout 120 node web/run-node.mjs $d/start32-wasm/app.wasm $d/start32.exe > $d/start32-got.txt 2>&1
  if diff <(grep -v '^_isatty' $d/start32-got.txt) <(grep -v '^_isatty' fixtures/ucrt/start.txt) > $d/32.diff; then echo "ucrt start, 32 bits: the same lines"
  else echo "ucrt start, 32 bits: differs (< ours, > expected):"; head -12 $d/32.diff; return 1; fi
  # text-mode streams, both widths, against Wine
  for a in 64 32; do
    exe=$d/text.exe; [ $a = 32 ] && exe=$d/text32.exe
    BASE=windows-x$([ $a = 64 ] && echo 64 || echo 86) tools/build-app.sh $exe $d/text-$a > out/ucrt-text$a.build.log 2>&1 || { echo "ucrt text, $a bits: build failed (out/ucrt-text$a.build.log)"; return 1; }
    SW_STRICT=1 timeout 120 node web/run-node.mjs $d/text-$a/app.wasm $exe > $d/text-$a.txt 2>&1
    cmp -s $d/text-$a.txt fixtures/ucrt/expected-text.txt || { echo "ucrt text, $a bits: differs from what it prints under Wine (< ours, > Wine):"; diff $d/text-$a.txt fixtures/ucrt/expected-text.txt | head -12; return 1; }
  done
  echo "ucrt text: $(wc -l < fixtures/ucrt/expected-text.txt) lines (text-mode streams, _set_fmode, _setmode) equal what it prints under Wine, 64 and 32 bits"
  # local time (rt/zone.c): the rule a host makes of its computer's zone, for 2026, then every function that tells local
  # time, for both widths: in a northern zone, a southern one, one without summer time, none, and by a rule that is not one
  local z a
  while read -r z _; do TZ=$z node --input-type=module -e 'import { zoneRule } from "./web/zone.mjs"; console.log(process.env.TZ, zoneRule(new Date(Date.UTC(2026, 5, 1))) || "none")'; done < fixtures/zone/rules.txt > $d/rules.txt
  cmp -s $d/rules.txt fixtures/zone/rules.txt || { echo "zone: web/zone.mjs's rules differ from fixtures/zone/rules.txt (< ours, > expected):"; diff $d/rules.txt fixtures/zone/rules.txt; return 1; }
  fixtures/zone/build.sh $d > /dev/null || { echo "zone: does not compile"; return 1; }
  for a in 64 32; do
    BASE=windows-x$([ $a = 64 ] && echo 64 || echo 86) tools/build-app.sh $d/zone-$a.exe $d/zone-$a > out/ucrt-zone$a.build.log 2>&1 || { echo "zone, $a bits: build failed (out/ucrt-zone$a.build.log)"; return 1; }
    for z in STD-1DST-2,M3.5.0/2:00,M10.5.0/3:00 STD-10DST-11,M10.1.0/2:00,M4.1.0/3:00 STD-5:30 "" STD-9,later; do
      echo "== SW_TZ=$z"; SW_TZ=$z SW_STRICT=1 timeout 120 node web/run-node.mjs $d/zone-$a/app.wasm $d/zone-$a.exe 2>&1
    done > $d/zone-$a.txt
    cmp -s $d/zone-$a.txt fixtures/zone/expected.txt || { echo "zone, $a bits: differs from fixtures/zone/expected.txt (< ours, > expected):"; diff $d/zone-$a.txt fixtures/zone/expected.txt | head -12; return 1; }
  done
  echo "zone: six computers' zones as rules; local time in five settings as the zones and Microsoft's pages say, 64 and 32 bits"
}
linux() {
  local d=out/linux-hello
  MUSL=$MUSL fixtures/linux-hello/build.sh $d > /dev/null || { echo "linux-hello: does not compile"; return 1; }
  tools/build-app.sh $d/hello $d/wasm > out/linux-hello.build.log 2>&1 || { echo "linux-hello: build failed (out/linux-hello.build.log)"; return 1; }
  # the C library: the program run here is the oracle
  $d/hello --pure one > $d/native.txt 2>&1; local want=$?
  SW_STRICT=1 node web/run-node.mjs $d/wasm/app.wasm $d/hello --pure one > $d/pure.txt 2>&1; local got=$?
  cmp -s $d/pure.txt $d/native.txt && [ $got = $want ] || { echo "linux-hello --pure differs from its run on this machine (< ours, > native; exit $got, $want):"; diff $d/pure.txt $d/native.txt | head -12; return 1; }
  # the machine: on the virtual clock, so the date it prints is the clock's first day
  SW_STRICT=1 SW_CLOCK=16667 node web/run-node.mjs $d/wasm/app.wasm $d/hello > $d/got.txt 2>&1
  cmp -s $d/got.txt fixtures/linux-hello/expected.txt || { echo "linux-hello differs from expected.txt (< ours, > expected):"; diff $d/got.txt fixtures/linux-hello/expected.txt | head -12; return 1; }
  echo "linux-hello: $(wc -l < $d/native.txt) lines equal its run on this machine, $(wc -l < fixtures/linux-hello/expected.txt) lines with the machine the runtime describes"
  # processes: the fixture's root is the file system, its program's module beside it (SW_ROOT, web/run-node.mjs)
  local p=out/linux-proc
  MUSL=$MUSL fixtures/linux-proc/build.sh $p/root > /dev/null || { echo "linux-proc: does not compile"; return 1; }
  tools/build-app.sh $p/root/bin/proc $p/wasm > out/linux-proc.build.log 2>&1 || { echo "linux-proc: build failed (out/linux-proc.build.log)"; return 1; }
  cp $p/wasm/app.wasm $p/root/bin/proc.wasm
  # natively: the same tree under its own path (the script's #! names /bin/proc there)
  rm -rf /tmp/pisco-linux-proc && mkdir -p /tmp/pisco-linux-proc/bin && cp $p/root/bin/proc /tmp/pisco-linux-proc/bin/ && printf '#!/tmp/pisco-linux-proc/bin/proc --script\n' > /tmp/pisco-linux-proc/bin/script && chmod +x /tmp/pisco-linux-proc/bin/script
  /tmp/pisco-linux-proc/bin/proc /tmp/pisco-linux-proc/bin/script > $p/native.txt 2>&1
  rm -f $p/memories.txt
  MEMORIES=$p/memories.txt SW_STRICT=1 SW_ROOT=$p/root SW_EXE=/bin/proc timeout 120 node --require ./tests/memories.cjs web/run-node.mjs $p/root/bin/proc.wasm $p/root/bin/proc /bin/script > $p/got.txt 2>&1
  cmp -s $p/got.txt $p/native.txt || { echo "linux-proc differs from its run on this machine (< ours, > native):"; diff $p/got.txt $p/native.txt | head -12; return 1; }
  # a fork copies its process's memory whole, so what the runtime adds ahead of its use is paid for in each, and the page
  # gives an ended process's memory only to one of just its size (docs/memory.md): all fit in 64 MiB and the stack's 8
  local copies most; copies=$(wc -l < $p/memories.txt); most=$(sort -n $p/memories.txt | tail -1)
  [ "$copies" -ge 4 ] && [ "$most" = 72 ] || { echo "linux-proc: $copies memories made, the largest of $most MiB; at least 4 expected, the largest of 72 MiB ($p/memories.txt)"; return 1; }
  echo "linux-proc: $(wc -l < $p/native.txt) lines (fork, pipes, execve, a script, wait4, longjmp, a fork with many blocks) equal its run on this machine; $copies memories, $most MiB at most"
  # a Linux drive (docs/spec/image.md#files): names by case, links, executable bits, in an image built by pisco
  local f=out/linux-files
  MUSL=$MUSL fixtures/linux-files/build.sh $f/root > /dev/null || { echo "linux-files: does not compile"; return 1; }
  mkdir -p $f/recipe && printf '# written by tests/run.sh linux: fixtures/linux-files as an image\nschema = 1\nname = "linux-files"\nfrom = "base/linux-x64:1"\n[[input]]\nid = "root"\nkind = "folder"\nfile = "../root"\nbuilt_by = "fixtures/linux-files/build.sh"\n[[extract]]\nkind = "folder"\ninput = "root"\napp = "/"\n[run]\nexe = "/files"\n' > $f/recipe/recipe.toml
  target/release/pisco build $f/recipe --out $f/image > $f/build.log 2>&1 || { echo "linux-files: pisco build failed ($f/build.log)"; return 1; }
  (cd $f/root && ./files) > $f/native.txt 2>&1
  SW_STRICT=1 timeout 120 target/release/pisco run $f/image > $f/got.txt 2>&1
  cmp -s $f/got.txt $f/native.txt || { echo "linux-files differs from its run on this machine (< ours, > native):"; diff $f/got.txt $f/native.txt | head -12; return 1; }
  echo "linux-files: $(wc -l < $f/native.txt) lines (Makefile and makefile, links, a script without its bit) equal its run on this machine"
}
expocounter() {
  local d=out/expo-counter want=recipes/expo-counter/traces/frames.txt size=$((720 * 1280 * 4)) t0 first pid
  target/release/pisco build recipes/expo-counter --out out/images/expo-counter > out/expo-counter.image.log 2>&1 || { echo "pisco build failed (out/expo-counter.image.log)"; return 1; }
  node tools/check-config.mjs out/images/expo-counter > $d/config.log 2>&1 || { echo "its config does not conform to docs/spec/config.schema.json:"; tail -3 $d/config.log; return 1; }
  # in Node: the button tapped once its frame is there, twice; it ends at the third frame (SW_EXIT_FRAMES)
  : > $d/input.txt; rm -f $d/frames.raw
  frames() { echo $(( $(stat -c %s $d/frames.raw 2> /dev/null || echo 0) / size )); }
  t0=$(date +%s%N)
  SW_INPUT=$d/input.txt SW_DUMP_RAW=$d/frames.raw SW_EXIT_FRAMES=3 timeout 120 target/release/pisco run out/images/expo-counter > $d/run.log 2>&1 & pid=$!
  for n in 1 2; do
    until [ "$(frames)" -ge $n ] || ! kill -0 $pid 2> /dev/null; do sleep 0.05; done
    [ $n = 1 ] && first=$(( ($(date +%s%N) - t0) / 1000000 ))
    echo "tap 360 740" >> $d/input.txt   # the button, in the frame's pixels (180, 370 dp)
  done
  wait $pid || { echo "it ended with an error:"; tail -3 $d/run.log; return 1; }
  [ "$(frames)" = 3 ] || { echo "$(frames) frames, not 3 (out/expo-counter/run.log)"; return 1; }
  for n in 0 1 2; do echo "count $n $(tail -c +$((n * size + 1)) $d/frames.raw | head -c $size | sha256sum | cut -c1-64)"; done > $d/frames.txt
  [ -z "${EXPO_RECORD:-}" ] || cp $d/frames.txt $want
  cmp -s $d/frames.txt $want || { echo "the frames are not the ones recorded in $want (< this run, > recorded):"; diff $d/frames.txt $want; return 1; }
  # in Chrome: the button clicked twice where the page shows it, the frames hashed by the page (hash=1) as Node's are
  local x=128 y=248 input=""   # the canvas is 227 by 404 at (14, 14) in the 1100 by 720 window: (360, 740) of the frame
  for e in 0.5:mousePressed 0.6:mouseReleased 1.5:mousePressed 1.6:mouseReleased; do
    input="$input,[${e%:*},\"Input.dispatchMouseEvent\",{\"type\":\"${e#*:}\",\"x\":$x,\"y\":$y,\"button\":\"left\",\"clickCount\":1}]"
  done
  # (and the player's own time from its start to the first frame, as a page around it is told: web/browser/main.js)
  local said="addEventListener('pisco', (e) => { if (e.detail.type === 'first-frame') console.log('player: the first frame ' + e.detail.ms + ' ms after it started') })"
  PAGE='hash=1' SW_EXIT_FRAMES=3 TIMEOUT=120 INPUT_AFTER='the first frame' INPUT="[${input#,}]" INIT_SCRIPT="$said" \
    node tools/run-chrome.mjs out/images/expo-counter > $d/chrome.log 2>&1 || { echo "in Chrome it ended with an error:"; tail -3 $d/chrome.log; return 1; }
  node -e 'const d = require("fs").readFileSync(process.argv[1]), n = +process.argv[2];
    for (let f = 0; (f + 1) * n <= d.length; f++) { let h = 2166136261 >>> 0; for (let i = f * n; i < (f + 1) * n; i += 4) for (const k of [2, 1, 0]) h = Math.imul(h ^ d[i + k], 16777619) >>> 0; console.log(h.toString(16).padStart(8, "0")); }' $d/frames.raw $size > $d/node-hashes.txt
  grep -o 'gpu frame [0-9]* [0-9a-f]*' $d/chrome.log | awk '{print $4}' > $d/chrome-hashes.txt
  cmp -s $d/node-hashes.txt $d/chrome-hashes.txt || { echo "in Chrome the frames are not Node's (< Node, > Chrome):"; diff $d/node-hashes.txt $d/chrome-hashes.txt | head -6; return 1; }
  local ms='s/.*the first frame, \([0-9]*\) ms.*/\1 ms/p'
  echo "expo-counter: 0, then 1 and 2 after two taps, the frames as recorded, the same three in Chrome; the first frame $first ms after pisco run started ($(sed -n "$ms" $d/run.log | head -1) in the module), in Chrome $(sed -n "$ms" $d/chrome.log | head -1) in the module, $(sed -n 's/^player: the first frame \([0-9]*\) ms.*/\1 ms/p' $d/chrome.log | head -1) in the player"
}
neofetch() {
  local d=out/neofetch want=recipes/neofetch/traces/pipe.txt
  target/release/pisco build recipes/neofetch --out out/images/neofetch > out/neofetch.image.log 2>&1 || { echo "pisco build failed (out/neofetch.image.log)"; return 1; }
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 target/release/pisco run out/images/neofetch > $d/got.txt 2>&1 || { echo "it ended with an error:"; tail -3 $d/got.txt; return 1; }
  [ -z "${NEOFETCH_RECORD:-}" ] || cp $d/got.txt $want
  cmp -s $d/got.txt $want || { echo "what it prints is not $want (< this run, > recorded):"; diff $d/got.txt $want | head -12; return 1; }
  # the system calls its processes make, for the progress map (tools/progress.mjs --refresh)
  SW_TRACE=1 SW_CLOCK=16667 timeout 300 target/release/pisco run out/images/neofetch > $d/trace.log 2>&1
  local forks execs; forks=$(grep -c '^pisco: fork: the child' $d/trace.log); execs=$(grep -c '^pisco: execve /' $d/trace.log)
  sed -n 's/^pisco: \([a-z_0-9]*\)(.*/\1/p' $d/trace.log | LC_ALL=C sort -u > $d/syscalls.txt
  SW_STRICT=1 SW_CLOCK=16667 SW_TTY=0 TIMEOUT=300 node tools/run-chrome.mjs out/images/neofetch 2>&1 | grep -v -e '^gpu: ' -e '^image: ' > $d/got-chrome.txt
  local trim="awk 1 | sed -e :a -e '/^\\n*\$/{\$d;N;ba' -e '}'"   # (the page's console has no last newline, nor the blank lines at the end)
  diff <(eval "$trim" < $want) <(eval "$trim" < $d/got-chrome.txt) > $d/chrome.diff || { echo "in Chrome it prints something else (< recorded, > Chrome):"; head -8 $d/chrome.diff; return 1; }
  echo "neofetch: $(wc -l < $want) lines as recorded, in strict mode, in Node and in Chrome; $forks processes forked, $execs programs executed"
}
cowsay() {
  local d=out/cowsay R=$PWD/out/cowsay/root n=0
  target/release/pisco build recipes/cowsay --out out/images/cowsay > out/cowsay.image.log 2>&1 || { echo "pisco build failed (out/cowsay.image.log)"; return 1; }
  # natively: the root's own perl, its library and its cows where they are here
  native() { local prog=$1; shift; PERL5LIB=$R/usr/lib/perl5/5.44.0/x86_64-linux:$R/usr/lib/perl5/5.44.0 COWPATH=$R/usr/share/cowsay/cows COWSAY_ONLY_COWPATH=1 $R/usr/bin/perl $R/usr/bin/$prog "$@"; }
  while IFS='|' read -r prog args; do
    n=$((n + 1)); eval "set -- $args"
    native "$prog" "$@" > $d/native-$n.txt 2>&1
    if [ "$prog" = cowsay ]; then SW_STRICT=1 timeout 300 target/release/pisco run out/images/cowsay -- "${@}" > $d/got-$n.txt 2>&1
    else SW_STRICT=1 SW_EXE=/usr/bin/$prog timeout 300 target/release/pisco run out/images/cowsay -- "${@}" > $d/got-$n.txt 2>&1; fi
    cmp -s $d/got-$n.txt $d/native-$n.txt || { echo "$prog $args: not what perl prints here (< ours, > native):"; diff $d/got-$n.txt $d/native-$n.txt | head -10; return 1; }
  done <<'RUNS'
cowsay|"Hello from PISCO"
cowsay|-f tux "a penguin, lifted"
cowsay|-e "^^" -T " U" -W 20 "a cow with other eyes and a tongue, its words wrapped at twenty columns"
cowsay|-f dragon -b "moo"
cowthink|"think different"
cowsay|-l
RUNS
  SW_STRICT=1 TIMEOUT=300 node tools/run-chrome.mjs out/images/cowsay 2>&1 | grep -v -e '^gpu: ' -e '^image: ' > $d/got-chrome.txt
  local trim="awk 1 | sed -e :a -e '/^\\n*\$/{\$d;N;ba' -e '}'"
  diff <(eval "$trim" < $d/native-1.txt) <(eval "$trim" < $d/got-chrome.txt) > $d/chrome.diff || { echo "in Chrome it prints something else (< native, > Chrome):"; head -8 $d/chrome.diff; return 1; }
  echo "cowsay: $n runs (cows, eyes, wrapping, cowthink, the list of cows) print what perl prints here; the first in Chrome too"
}
fastfetch() {
  local d=out/fastfetch want=recipes/fastfetch/traces/pipe.txt
  SPLIT=16 tools/build-app.sh $d/fastfetch $d/wasm > out/fastfetch.build.log 2>&1 || { echo "build failed (out/fastfetch.build.log)"; return 1; }
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/wasm/app.wasm $d/fastfetch --pipe -l none > $d/got.txt 2>&1 || { echo "it ended with an error:"; tail -3 $d/got.txt; return 1; }
  [ -z "${FASTFETCH_RECORD:-}" ] || cp $d/got.txt $want
  # the system calls it makes, for the progress map (tools/progress.mjs --refresh)
  SW_TRACE=1 SW_CLOCK=16667 timeout 300 node web/run-node.mjs $d/wasm/app.wasm $d/fastfetch --pipe -l none 2>&1 | sed -n 's/^pisco: \([a-z_0-9]*\)(.*/\1/p' | LC_ALL=C sort -u > $d/syscalls.txt
  cmp -s $d/got.txt $want || { echo "what it prints is not $want (< this run, > recorded):"; diff $d/got.txt $want | head -12; return 1; }
  target/release/pisco build recipes/fastfetch --out out/images/fastfetch > out/fastfetch.image.log 2>&1 || { echo "pisco build failed (out/fastfetch.image.log)"; return 1; }
  SW_STRICT=1 SW_CLOCK=16667 timeout 300 target/release/pisco run out/images/fastfetch -- --pipe -l none > $d/got-image.txt 2>&1
  cmp -s $d/got-image.txt $want || { echo "its image prints something else (< the image, > recorded):"; diff $d/got-image.txt $want | head -12; return 1; }
  echo "fastfetch: $(wc -l < $want) lines as recorded, in strict mode, from the lifted program and from its image"
}
bench() {
  tools/build-app.sh fixtures/bench/$R/bench.exe out/bench > out/bench.build.log 2>&1 || { echo "build failed (out/bench.build.log)"; return 1; }
  local want got; want=$(fixtures/bench-native/target/release/bench-native | grep -o 'checksum [0-9a-f]*')
  # (its times kept in out/bench.txt and said, with the load: tools/perf/ab.sh compares them with another commit's)
  node web/run-node.mjs out/bench/app.wasm fixtures/bench/$R/bench.exe > out/bench.txt 2>&1; got=$(grep -o 'checksum [0-9a-f]*' out/bench.txt)
  [ -n "$want" ] && [ "$want" = "$got" ] && echo "$(wc -l <<<"$want") checksums equal the native build's; ms: $(awk '{ for (i = 3; i < NF; i++) if ($i == "ms" && $(i + 1) == "checksum") { printf "%s%s %s", s, $1, $(i - 1); s = ", " } }' out/bench.txt) (load $(cut -d' ' -f1 /proc/loadavg 2> /dev/null || echo '?'))" || { echo "checksums differ from the native build's"; return 1; }
}
loops() {
  local d=out/loops ok=0 w
  fixtures/loops/build.sh $d > /dev/null 2> $d.build.log || { echo "does not compile ($d.build.log)"; return 1; }
  for w in 64 32; do
    local exe=$d/loops${w/64/}.exe other=x86; [ $w = 32 ] && other=x64
    tools/build-app.sh $exe $d/wasm$w > $d/wasm$w.build.log 2>&1 || { echo "$w-bit: build failed ($d/wasm$w.build.log)"; return 1; }
    grep -q 'AGAIN_F(' $d/wasm$w/app*.c || { echo "$w-bit: no loop of the lifted C keeps its flags as it enters its function again"; ok=1; }
    grep -Eq '; [1-9][0-9]* of them have a call inside' $d/wasm$w.build.log || { echo "$w-bit: no loop with a call inside counts its rounds"; ok=1; }
    SW_STRICT=1 timeout 300 node web/run-node.mjs $d/wasm$w/app.wasm $exe > $d/got$w.txt 2>&1
    if grep -v "^$other:" fixtures/loops/expected.txt | cmp -s - $d/got$w.txt; then echo "$w-bit: $(wc -l < $d/got$w.txt) lines equal the native build's"
    else echo "$w-bit: differs from the native build (< ours, > native):"; grep -v "^$other:" fixtures/loops/expected.txt | diff $d/got$w.txt - | head -12; ok=1; fi
    # again with the flag the recipes of large programs give the compiler, which then takes other ways (recipes/*/recipe.toml, opt)
    OPT="-O2 -mllvm -enable-gvn-memdep=false" tools/build-app.sh $exe $d/opt$w > $d/opt$w.build.log 2>&1 || { echo "$w-bit, the recipes' flag: build failed ($d/opt$w.build.log)"; return 1; }
    SW_STRICT=1 timeout 300 node web/run-node.mjs $d/opt$w/app.wasm $exe > $d/got-opt$w.txt 2>&1
    if grep -v "^$other:" fixtures/loops/expected.txt | cmp -s - $d/got-opt$w.txt; then echo "$w-bit, the recipes' flag: the same"
    else echo "$w-bit, the recipes' flag: differs from the native build (< ours, > native):"; grep -v "^$other:" fixtures/loops/expected.txt | diff $d/got-opt$w.txt - | head -12; ok=1; fi
  done
  return $ok
}
chrome() {
  local n exe out pass bad ok=0
  for n in hello threads cxx; do
    case $n in cxx) exe=fixtures/cxx/eh.exe ;; *) exe=fixtures/$n/$R/$n.exe ;; esac
    [ -f "out/regress-$n/app.wasm" ] || tools/build-app.sh "$exe" "out/regress-$n" > "out/regress-$n.build.log" 2>&1 || { echo "$n: build failed"; ok=1; continue; }
    out=$(TIMEOUT=300 node tools/run-chrome.mjs "out/regress-$n/app.wasm" "$exe" 2>&1); pass=$(grep -c '^\[PASS\]' <<<"$out"); bad=$(grep -c '^\[FAIL\]' <<<"$out")
    echo "$n: $pass passed, $bad failed"; { [ "$pass" -gt 0 ] && [ "$bad" = 0 ]; } || ok=1
  done
  # the page records a debug run when its address asks (docs/debug-runs.md#a-game-in-a-page): its server keeps it, the
  # reader reads it, with what the app printed and how it ended
  if [ -f out/regress-hello/app.wasm ]; then
    local runs=out/regress-hello/debug-runs said; rm -rf "$runs"
    out=$(SW_DEBUG_RUN=$runs SW_DEBUG_TAGS=test=chrome PAGE='mark=passed=^\[PASS\]' TIMEOUT=300 node tools/run-chrome.mjs out/regress-hello/app.wasm "fixtures/hello/$R/hello.exe" 2>&1)
    said=$(node tools/debug-run.mjs "$runs" 2>&1)
    if grep -q 'debug run .*: all of it is sent' <<<"$out" && grep -q 'test=chrome .*, in a page' <<<"$said" && grep -q 'ended with [0-9]* after .*marks: passed' <<<"$said" && ls "$runs"/*/files/log-000001.txt.gz > /dev/null 2>&1; then echo "hello, as a debug run: kept and read"
    else echo "hello, as a debug run: not as it must be:"; grep 'debug run' <<<"$out" | head -3; head -4 <<<"$said"; ok=1; fi
  fi
  # the 32-bit apps, when the win32 step has built them
  if [ -f out/hello32/app.wasm ]; then
    out=$(TIMEOUT=300 node tools/run-chrome.mjs out/hello32/app.wasm fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe 2>&1); pass=$(grep -c '^\[PASS\]' <<<"$out")
    echo "hello32: $pass passed, $(grep -c '^\[FAIL\]' <<<"$out") failed"; [ "$pass" = 7 ] || ok=1
  fi
  # the Linux app, when the linux step has built it: the same text as in Node
  if [ -f out/linux-hello/wasm/app.wasm ]; then
    SW_STRICT=1 SW_CLOCK=16667 TIMEOUT=300 node tools/run-chrome.mjs out/linux-hello/wasm/app.wasm out/linux-hello/hello 2>&1 | grep -v -e '^$' -e '^gpu: ' > out/linux-hello/got-chrome.txt
    if cmp -s out/linux-hello/got-chrome.txt fixtures/linux-hello/expected.txt; then echo "linux-hello: equal to expected.txt"; else echo "linux-hello: differs from expected.txt"; ok=1; fi
  fi
  if [ -f out/x87/wasm/app.wasm ]; then
    TIMEOUT=300 node tools/run-chrome.mjs out/x87/wasm/app.wasm out/x87/x87.exe 2>&1 | grep -v -e '^$' -e '^gpu: ' > out/x87/got-chrome.txt   # the page's own first line names the GPU
    if cmp -s out/x87/got-chrome.txt fixtures/x87/expected.txt; then echo "x87: equal to what it prints under Wine"; else echo "x87: differs from what it prints under Wine"; ok=1; fi
  fi
  return $ok
}
montezuma2600() {
  local rom=${MONTEZUMA_2600_ROM:-$HOME/games/montezuma_revenge.bin} py=$HOME/tools/ale-venv/bin/python d=out/montezuma2600 seed frames
  BASE=atari-2600 tools/build-app.sh "$rom" $d > $d.build.log 2>&1 || { echo "build failed ($d.build.log)"; return 1; }
  for seed in 0 1 2; do
    frames=1500; [ $seed = 0 ] && frames=500   # seed 0: no input at all
    "$py" -I tools/oracle-stella/oracle.py play "$rom" $frames $seed $d/stella-$seed.txt $d/keys-$seed.json $d/stella-$seed.rgb > $d/stella-$seed.log 2>&1 || { echo "Stella did not run it ($d/stella-$seed.log)"; return 1; }
    SW_DUMP_RAW=$d/pisco-$seed.rgba SW_KEYS="$(cat $d/keys-$seed.json)" SW_TRACE=3 SW_CLOCK=16667 SW_MAX_FRAMES=$((frames + 70)) timeout 600 node web/run-node.mjs $d/app.wasm "$rom" > $d/run-$seed.log 2>&1
    echo -n "seed $seed: "; "$py" -I tools/oracle-stella/oracle.py compare $d/stella-$seed.txt $d/run-$seed.log || return 1
    echo -n "seed $seed: "; "$py" -I tools/oracle-stella/oracle.py compare-screen $d/stella-$seed.rgb $d/pisco-$seed.rgba || return 1
    rm -f $d/stella-$seed.rgb $d/pisco-$seed.rgba   # (200 MB a game)
  done
  local r=recipes/montezumas-revenge-2600 s=recipes/montezumas-revenge-2600/sessions/first-room.json
  target/release/pisco build $r --input rom="$rom" --out $d/image > $d/image.log 2>&1 || { echo "pisco build failed ($d/image.log)"; return 1; }
  node tools/check-config.mjs $d/image > $d/check-config.log 2>&1 || { echo "the image's config is not the spec's ($d/check-config.log)"; return 1; }
  "$py" -I tools/oracle-stella/oracle.py session "$rom" $s $d/stella-session.txt $d/stella-session.rgb > $d/stella-session.log 2>&1 || { echo "Stella did not play the session ($d/stella-session.log)"; return 1; }
  SW_DUMP_RAW=$d/pisco-session.rgba SW_TRACE=3 SW_CLOCK=16667 timeout 600 target/release/pisco run $d/image --session $s > $d/run-session.log 2>&1
  grep -q '^pisco: session done' $d/run-session.log || { echo "the session did not reach its end ($d/run-session.log)"; return 1; }
  echo -n "session: "; "$py" -I tools/oracle-stella/oracle.py compare $d/stella-session.txt $d/run-session.log || return 1
  echo -n "session: "; "$py" -I tools/oracle-stella/oracle.py compare-screen $d/stella-session.rgb $d/pisco-session.rgba || return 1
  rm -f $d/stella-session.rgb $d/pisco-session.rgba
}
# a recipe's image built by pisco build and its config checked against the spec's: image_of <recipe> <out> [build options]
image_of() {
  local r=$1 d=$2; shift 2; mkdir -p $d
  target/release/pisco build recipes/$r "$@" --out $d/image > $d/build.log 2>&1 || { echo "pisco build failed ($d/build.log)"; return 1; }
  node tools/check-config.mjs $d/image > $d/check-config.log 2>&1 || { echo "the image's config is not the spec's ($d/check-config.log)"; return 1; }
}
stockfish() {
  local d=out/stockfish nodes
  image_of stockfish $d --input program="$SF_ZIP" || return 1
  timeout 1800 target/release/pisco run $d/image > $d/run.log 2>&1   # (bench: the recipe's argument)
  nodes=$(grep -o 'Nodes searched *: *[0-9]*' $d/run.log | grep -o '[0-9]*$')
  [ "$nodes" = 2497913 ] || { echo "bench: ${nodes:-no} nodes, not 2,497,913 ($d/run.log)"; return 1; }
  echo "bench: 2,497,913 nodes, the release's"
}
ps5raymarch() {
  local d=out/ps5-raymarch-image
  image_of ps5-raymarch $d --input release="$PS5_ZIP" || return 1
  SW_CLOCK=16667 timeout 900 target/release/pisco run $d/image -- --smoke-test > $d/run.log 2>&1
  grep -q '^\[showcase-smoke\] complete frames=180 scenes=3' $d/run.log || { echo "the smoke test did not complete ($d/run.log)"; return 1; }
  echo "smoke test: 180 frames, 3 scenes"
}
daggerfall() {
  local d=out/daggerfall-image sha
  sha=$(sha256sum "$DAGGER/FALL.EXE" | cut -c1-64)
  [ "$sha" = 0c89487dc2e08f5a811c548d509d873fc7c868c6ab5b191cdca087ccff4c1bea ] || { echo "$DAGGER/FALL.EXE is not Steam's 1.07.213 (sha256 $sha)"; return 1; }
  image_of daggerfall $d --input folder="$DAGGER" || return 1
  SW_CLOCK=16667 SW_MAX_FRAMES=900 timeout 900 target/release/pisco run $d/image > $d/run.log 2>&1
  grep -q 'dos: 900 frames presented' $d/run.log || { echo "it stopped before 900 frames ($d/run.log)"; tail -3 $d/run.log; return 1; }
  echo "900 frames presented"
}
arena() {
  local d=out/arena-image sha n pids=()
  sha=$(sha256sum "$ARENA/ACD.EXE" | cut -c1-64)
  [ "$sha" = 40dfed48a66154feeda2dc33b9549570b4392874750101f264e7de25ece98a7d ] || { echo "$ARENA/ACD.EXE is not Steam's 1.07 (sha256 $sha)"; return 1; }
  image_of arena $d --input folder="$ARENA" || return 1
  for n in 1 2; do
    SW_STRICT=1 SW_TRACE=1 SW_CLOCK=16667 SW_SESSION=recipes/arena/sessions/first-dungeon.json timeout 600 target/release/pisco run $d/image > $d/run$n.log 2>&1 & pids+=($!)
  done
  for n in "${pids[@]}"; do wait $n || { echo "the session ended with exit code $? ($d/run1.log, $d/run2.log)"; tail -3 $d/run1.log | cut -c1-300; return 1; }; done
  [ "$(grep -o 'checkpoint [a-z]*' $d/run1.log | cut -d' ' -f2 | tr '\n' ' ')" = "menu cell key gate rat end " ] && grep -q 'session done' $d/run1.log || { echo "the session did not reach its end ($d/run1.log)"; tail -3 $d/run1.log | cut -c1-300; return 1; }
  # (the rat's sound is looked for when it is met: past the gate)
  grep -q 'open rats.voc' $d/run1.log || { echo "the gate was not passed: no rat ($d/run1.log)"; return 1; }
  grep -q 'OPL3 note on' $d/run1.log || { echo "no music ($d/run1.log)"; return 1; }
  cmp -s $d/run1.log $d/run2.log || { echo "two runs of the session differ: $d/run1.log, $d/run2.log"; return 1; }
  echo "a new game to the first rat: $(grep -o 'session done: .*' $d/run1.log), twice the same"
}
nam() {
  local d=out/nam-image want=recipes/nam/traces/base-camp.txt k
  image_of nam $d --input folder="$NAM" || return 1
  rm -rf $d/saves.1 $d/saves.2
  for k in 1 2; do SW_CLOCK=16667 timeout 900 target/release/pisco run $d/image --session recipes/nam/sessions/base-camp.json --saves $d/saves.$k > $d/run.$k.log 2>&1 & done; wait
  grep -q 'the program ends (int 21h 4Ch, code 0)' $d/run.1.log || { echo "the game did not reach its own end ($d/run.1.log)"; tail -3 $d/run.1.log | cut -c1-300; return 1; }
  grep '^pisco: checkpoint ' $d/run.1.log | sed 's/^pisco: //' > $d/checkpoints.txt
  diff <(grep -v '^#' $want) $d/checkpoints.txt > $d/checkpoints.diff || { echo "the session's checkpoints are not the recorded ones (< $want, > this run):"; head -6 $d/checkpoints.diff; return 1; }
  cmp -s $d/run.1.log $d/run.2.log || { echo "two runs of the session differ: $d/run.1.log, $d/run.2.log"; return 1; }
  [ -s $d/saves.1/game0.sav ] || [ -n "$(find $d/saves.1 -name game0.sav -size +0)" ] || { echo "no saved game in $d/saves.1"; return 1; }
  echo "session: $(wc -l < $d/checkpoints.txt) checkpoints as recorded, a game saved and loaded, the game's own end; two runs give the same log"
}
postal() {
  local d=out/postal-image s want got rc run=()
  tools/build-postal.sh > out/postal.build.log 2>&1 || { echo "its program does not build (out/postal.build.log)"; return 1; }
  image_of postal $d --input game="$POSTAL" || return 1
  # a level played and a game saved, the menu, and the way out, side by side: strict, each checkpoint at its frame
  for s in menu level exit; do rm -rf $d/saves-$s; done
  for s in menu level exit; do
    SW_STRICT=1 SW_CLOCK=16667 timeout 300 target/release/pisco run $d/image --saves $d/saves-$s --session recipes/postal/sessions/$s.json > $d/$s.log 2>&1 &
    run+=($!)
  done
  for s in menu level exit; do
    wait "${run[0]}"; rc=$?; run=("${run[@]:1}")
    [ $rc = 0 ] || { echo "$s: ended with status $rc ($d/$s.log)"; tail -n 2 $d/$s.log; wait; return 1; }
    [ $s = exit ] || grep -q '^pisco: session done' $d/$s.log || { echo "$s: the session did not come to its end ($d/$s.log)"; tail -n 2 $d/$s.log; wait; return 1; }
    got=$(sed -n 's/^pisco: checkpoint \([^ ]*\) frame \([0-9]*\):.*/\1 \2/p' $d/$s.log); want=$(cat recipes/postal/traces/$s.txt)
    [ "$got" = "$want" ] || { echo "$s: its checkpoints differ from recipes/postal/traces/$s.txt (< ours, > expected; $d/$s.log)"; diff <(echo "$got") <(echo "$want"); tail -n 2 $d/$s.log; wait; return 1; }
  done
  [ -n "$(find $d/saves-level -iname 0.gme -size +0)" ] || { echo "level: no game was saved in $d/saves-level"; return 1; }
  grep -q 'session done' $d/exit.log && { echo "exit: the game did not end ($d/exit.log)"; return 1; }
  [ -n "$(find $d/saves-exit -iname postal.ini -size +0)" ] || { echo "exit: the settings were not written ($d/saves-exit)"; return 1; }
  echo "strict, in Node: the menu, the first level played and a game saved, and the way out: $(cat recipes/postal/traces/*.txt | wc -l) checkpoints at their frames"
}
duke() {
  local d=out/duke-image sha n
  sha=$(sha256sum "$DUKE/DUKE3D.EXE" | cut -c1-64)
  [ "$sha" = cbcb71b33df0b7ac477746f787a6d5d7e2910a35b257f27a6e4a96b60de83f70 ] || { echo "$DUKE/DUKE3D.EXE is not Megaton's 1.5 (sha256 $sha)"; return 1; }
  image_of duke-nukem-3d $d --input folder="$DUKE" || return 1
  SW_CLOCK=16667 SW_SESSION=recipes/duke-nukem-3d/sessions/first-level.json timeout 300 target/release/pisco run $d/image > $d/run.log 2>&1 || { echo "the session did not end well ($d/run.log)"; tail -3 $d/run.log; return 1; }
  n=$(grep -c '^pisco: checkpoint ' $d/run.log)
  grep -q '^pisco: session done' $d/run.log && [ "$n" = 8 ] || { echo "the session stopped early, $n of 8 checkpoints ($d/run.log)"; tail -3 $d/run.log; return 1; }
  grep -q 'VESA mode 0x103, 800x600' $d/run.log || { echo "it did not set 800x600 ($d/run.log)"; return 1; }
  echo "the session played: a new game, a save, a load ($n checkpoints)"
}
nd() {
  RECIPE=recipes/narbacular-drop/recipe.toml SPLIT=16 OPT=-O1 tools/build-app.sh "$ND/Narbacular Drop.exe" out/nd > out/nd.build.log 2>&1 || { echo "build failed (out/nd.build.log)"; return 1; }
  # start-up, every call traced: a session of one empty step ends the run when the first frame has been presented
  SW_STRICT=1 SW_TRACE=2 SW_SESSION_STEPS='wait 0' timeout 300 node web/run-node.mjs out/nd/app.wasm "$ND/Narbacular Drop.exe" > out/nd.run.log 2>&1
  grep -q 'Direct3DCreate9' out/nd.run.log || { echo "did not reach Direct3DCreate9:"; tail -3 out/nd.run.log; return 1; }
  python3 -I tools/oracle-wine/trace-diff.py recipes/narbacular-drop/traces/start.txt out/nd.run.log --until Direct3DCreate9 || return 1
  # the session: menu, story, tutorial, the first level
  local want=recipes/narbacular-drop/traces/menu-to-level.txt code n
  nd_session > out/nd.session.log 2>&1; code=$?
  [ $code = 0 ] || { echo "the session ended with exit code $code:"; tail -3 out/nd.session.log | cut -c1-300; return 1; }
  grep -E '^pisco: (checkpoint |session done)' out/nd.session.log | sed 's/^pisco: //' > out/nd.session.checkpoints.txt
  grep -q '^session done' out/nd.session.checkpoints.txt || { echo "the session did not reach its end:"; tail -3 out/nd.session.log | cut -c1-300; return 1; }
  [ -z "${ND_RECORD:-}" ] || { grep '^#' $want > out/nd.session.head.txt; cat out/nd.session.head.txt out/nd.session.checkpoints.txt > $want; }
  diff <(grep -v '^#' $want) out/nd.session.checkpoints.txt > out/nd.session.diff || { echo "the session's checkpoints are not the recorded ones (< $want, > this run):"; head -6 out/nd.session.diff; return 1; }
  nd_session > out/nd.session.2.log 2>&1
  cmp -s out/nd.session.log out/nd.session.2.log || { echo "two runs of the session differ: out/nd.session.log, out/nd.session.2.log"; return 1; }
  # what reached the GPU ring: counted and checked by the null back end; the shaders this run made, by naga
  grep -q '^pisco: gpu (null back end): .* 0 of the records were inconsistent$' out/nd.session.log || { echo "the null GPU back end did not find the session's records consistent:"; grep '^pisco: gpu' out/nd.session.log | tail -3 | cut -c1-300; return 1; }
  local shaders="naga is not installed: its shaders were not validated"
  if command -v naga > /dev/null; then shaders=$(tests/gfx/d3d9-ffp.sh out/nd.session.log 2>&1) || { echo "the session's shaders: $shaders"; return 1; }; shaders="its $(wc -l < out/ffp/run-keys.txt) shaders pass naga"; fi
  n=$(grep -c '^checkpoint ' out/nd.session.checkpoints.txt)
  echo "session: $n checkpoints as recorded, $(sed -n 's/^session done: .*, \([0-9]*\) frames$/\1/p' out/nd.session.checkpoints.txt) frames, two runs give the same log"
  echo "$(sed -n 's/^pisco: gpu (null back end): \(.*\); 0 of the records were inconsistent$/\1/p' out/nd.session.log), all consistent, and $shaders"
}
d3dx() {
  fixtures/d3dx/build.sh out/d3dx "$D3DX_DLL" > /dev/null || return 1
  tools/build-app.sh out/d3dx/d3dx.exe out/d3dx/wasm > out/d3dx.build.log 2>&1 || { echo "build failed (out/d3dx.build.log)"; return 1; }
  SW_STRICT=1 timeout 600 node web/run-node.mjs out/d3dx/wasm/app.wasm out/d3dx/d3dx.exe > out/d3dx/got.txt 2>&1
  if cmp -s out/d3dx/got.txt fixtures/d3dx/expected.txt; then echo "the preprocessed text and 3 bytecodes equal what Microsoft's D3DX makes under Wine"
  else echo "differs from Wine's (< ours, > Wine):"; diff out/d3dx/got.txt fixtures/d3dx/expected.txt | head -8; return 1; fi
}
pagebuild() {
  cargo build -q --release -p pisco -p pisco-lifter && cargo build -q --release --target wasm32-wasip1 -p pisco -p pisco-lifter || return 1
  node --no-warnings tests/pagebuild.mjs || return 1
  [ -n "${PAGEBUILD_PREPARE_ONLY:-}" ] && return 0
  # (the builder's compiler, COMPILER: clang-wasm, fetched by packaging/toolchain.lock, unless CLANG_WASM says one; or yowasp)
  if [ "${COMPILER:-clang-wasm}" = clang-wasm ] && [ -z "${CLANG_WASM:-}" ]; then tools/setup-toolchain.sh clang-wasm > /dev/null || return 1; fi
  tools/builder-bundle.sh out/pagebuild/bundle hello32 stockfish ps5-raymarch > /dev/null || return 1
  # Node 24 now and then ends with a V8 fatal error while many wasm modules come and go (nodejs/node#67556: about one
  # run in 100 for others, more here): run again then, once, and say it. Any other failure is the step's
  local o=out/pagebuild/builder.log rc
  node --no-warnings tests/pagebuild-builder.mjs > $o 2>&1; rc=$?
  if [ $rc != 0 ] && grep -q 'Check failed: jit_page' $o; then
    echo "(Node ended with V8's jit_page error, nodejs/node#67556: run again)"
    node --no-warnings tests/pagebuild-builder.mjs > $o 2>&1; rc=$?
  fi
  cat $o; return $rc
}
gdi() {
  mkdir -p out/gdi
  cc -O1 -DFONT_NO_EMBED -Irt/windows-x86 tests/gdi/fonts.c rt/windows-x86/font.c -lm -o out/gdi/fonts || return 1
  out/gdi/fonts rt/windows-x86/fonts > out/gdi/fonts.txt || return 1
  local probe=out/oracle/narbacular-drop/gdiprobe.txt
  [ -f $probe ] || { echo "$(grep -c '^font ' out/gdi/fonts.txt) fonts measured; no answers of Wine's in $probe to compare with (tools/oracle-wine/gdiprobe.c)"; return 0; }
  python3 -I tools/oracle-wine/gdi-compare.py $probe out/gdi/fonts.txt
}
nd_session() { SW_STRICT=1 SW_CLOCK=16667 SW_D3D9_STATS=1 SW_SESSION=recipes/narbacular-drop/sessions/menu-to-level.json timeout 600 node web/run-node.mjs out/nd/app.wasm "$ND/Narbacular Drop.exe"; }
ND=${ND:-$HOME/.pisco/oracle/prefix-narbacular-drop/drive_c/Program Files (x86)/Narbacular Drop}
D3DX_DLL=${D3DX_DLL:-$HOME/untrusted/tag/cab/d3dx9_35.dll}
FMODEX_DLL=${FMODEX_DLL:-$HOME/games/bioshock-remastered/Build/Final/fmodex.dll}
REDIST=${REDIST:-$HOME/untrusted/vcredist/x/Contents/VC/Redist/MSVC/14.44.35112/x64/Microsoft.VC143.CRT}; export REDIST
WINSDK=${WINSDK:-$HOME/winsdk}
SF_ZIP=${SF_ZIP:-$HOME/untrusted/stockfish19/stockfish-windows-x86-64-universal.zip}
PS5_ZIP=${PS5_ZIP:-out/ps5-raymarch/raymarch-techdemo-1.4.zip}
POSTAL=${POSTAL:-$HOME/games/postal}
DAGGER=${DAGGER:-$HOME/games/daggerfall/DAGGER}
ARENA=${ARENA:-$HOME/games/arena/ARENA}
NAM=${NAM:-$HOME/games/nam/NAM}
DUKE=${DUKE:-$HOME/games/duke/gameroot/classic}
# (Microsoft's 32-bit DLLs, never in the repository: a folder of the tester's, else, in WSL, Windows' own: SysWOW64)
SYSWOW64=${SYSWOW64:-/mnt/c/Windows/SysWOW64}
VC110=${VC110:-$HOME/games/vc110}; [ -f "$VC110/msvcr110.dll" ] || [ ! -f "$SYSWOW64/msvcr110.dll" ] || VC110=$SYSWOW64
D3DCOMPILER32=${D3DCOMPILER32:-$HOME/games/d3dcompiler32/d3dcompiler_47.dll}
# (Windows' own is passed over where it takes functions from msvcp_win.dll, as Windows 11's does: the 32-bit runtime does not know all that such a one asks for)
D3DCOMPILER32_WHY=
for f in "$SYSWOW64/d3dcompiler_47.dll" "$SYSWOW64/D3DCompiler_47.dll" "$SYSWOW64/D3DCOMPILER_47.dll"; do
  if [ -f "$D3DCOMPILER32" ] || [ ! -f "$f" ]; then continue; fi
  if LC_ALL=C grep -qa 'msvcp_win\.dll' "$f"; then D3DCOMPILER32_WHY="; the one in $SYSWOW64 is passed over: it needs functions the 32-bit runtime does not know yet"; else D3DCOMPILER32=$f; fi
done; export D3DCOMPILER32
case " $p " in "  "|*" build "*) ;; *)   # a part whose steps need what `build` makes
  BUILD_ONLY=1 step made build ;; esac
for s in ${*:-$default}; do case $s in
  guard)  LINES_SHOWN=2 step guard guard ;;
  steps)  step steps tests/steps.sh ;;
  gates)  step gates node tests/gates.mjs ;;
  build)  step build build ;;
  layout) step layout tests/layout.sh ;;
  gen)    step gen tests/gen.sh ;;
  pagebuild) if rustup target list --installed 2> /dev/null | grep -qx wasm32-wasip1; then LINES_SHOWN=7 step pagebuild pagebuild; else echo "skip  pagebuild: no wasm32-wasip1 target (tools/setup-toolchain.sh rust)"; fi ;;
  spec) step spec tests/spec.sh ;;
  store) step store tests/store.sh ;;
  bigapp) LINES_SHOWN=3 step bigapp tests/bigapp.sh ;;
  servecache) step servecache node tests/serve-cache.mjs ;;
  bigfile) if can bigfile tests/big-file.sh; then MINGW=$MINGW step bigfile tests/big-file.sh; fi ;;
  pagereads) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then LINES_SHOWN=2 MINGW=$MINGW step pagereads tests/page-reads.sh
             else echo "skip  pagereads: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  stops)  if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then LINES_SHOWN=2 MINGW=$MINGW step stops tests/page-stops.sh
          else echo "skip  stops: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  node)   LINES_SHOWN=8 step node tests/regress.sh ;;
  bench)  step bench bench ;;
  loops)  LINES_SHOWN=2 step loops loops ;;
  order)  if [ -d "$MINGW" ]; then step order order; else echo "skip  order: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  insn)   if can insn tools/proofs/x86/native.sh; then step insn tools/proofs/x86/native.sh test out/insn; fi ;;
  insn32) if can insn32 tools/proofs/x86/native32.sh; then LINES_SHOWN=4 step insn32 tools/proofs/x86/native32.sh test out/insn32; fi ;;
  insnseq) if can insnseq tools/proofs/x86/seq.sh; then step insnseq tools/proofs/x86/seq.sh test out/insnseq; fi ;;
  insnseq32) if can insnseq32 tools/proofs/x86/seq32.sh; then step insnseq32 tools/proofs/x86/seq32.sh test out/insnseq32; fi ;;
  cost)   if can cost python3 tools/perf/cost.py; then step cost python3 tools/perf/cost.py; fi ;;
  perf)   LINES_SHOWN=16 step perf tools/perf/ab.sh "${PERF_REF:-$(git merge-base HEAD origin/main 2> /dev/null || echo baseline)}" ${PERF_WHAT:-} ;;
  rv64insn) if can rv64insn tools/proofs/rv64/check.sh; then step rv64insn tools/proofs/rv64/check.sh test out/rv64insn; fi ;;
  a64insn) if can a64insn tools/proofs/a64/check.sh; then step a64insn tools/proofs/a64/check.sh test out/a64insn; fi ;;
  a64svc) if command -v clang > /dev/null; then LINES_SHOWN=2 step a64svc tests/a64svc/run.sh; else echo "skip  a64svc: no clang"; fi ;;
  a64bench) if clang -print-targets 2> /dev/null | grep -q aarch64 && command -v ld.lld > /dev/null; then step a64bench tests/a64bench/run.sh; else echo "skip  a64bench: no clang with its AArch64 target, or no ld.lld"; fi ;;
  a64calls) if clang -print-targets 2> /dev/null | grep -q aarch64 && clang -print-targets 2> /dev/null | grep -q wasm32 && command -v ld.lld > /dev/null; then step a64calls tests/a64calls/run.sh; else echo "skip  a64calls: no clang with its AArch64 and wasm32 targets, or no ld.lld"; fi ;;
  a64hle) if clang -print-targets 2> /dev/null | grep -q aarch64 && command -v ld.lld > /dev/null; then step a64hle tests/a64hle/run.sh; else echo "skip  a64hle: no clang with its AArch64 target, or no ld.lld"; fi ;;
  a64flags) if clang -print-targets 2> /dev/null | grep -q aarch64 && command -v ld.lld > /dev/null; then step a64flags tests/a64flags/run.sh; else echo "skip  a64flags: no clang with its AArch64 target, or no ld.lld"; fi ;;
  a64fma) if clang -print-targets 2> /dev/null | grep -q wasm32 && command -v wasm-ld > /dev/null && command -v "${NODE:-node}" > /dev/null; then step a64fma tests/a64fma/run.sh; else echo "skip  a64fma: no clang with its wasm32 target, no wasm-ld or no node"; fi ;;
  a64xregs) if clang -print-targets 2> /dev/null | grep -q aarch64 && command -v ld.lld > /dev/null; then step a64xregs tests/a64xregs/run.sh; else echo "skip  a64xregs: no clang with its AArch64 target, or no ld.lld"; fi ;;
  a64ic) if clang -print-targets 2> /dev/null | grep -q aarch64 && command -v ld.lld > /dev/null && command -v llvm-nm > /dev/null && command -v llvm-objdump > /dev/null; then step a64ic tests/a64ic/run.sh; else echo "skip  a64ic: no clang with its AArch64 target, ld.lld, llvm-nm or llvm-objdump"; fi ;;
  a64a2w) if clang -print-targets 2> /dev/null | grep -q aarch64 && clang -print-targets 2> /dev/null | grep -q wasm32 && command -v ld.lld > /dev/null && command -v wasm-ld > /dev/null && command -v "${NODE:-node}" > /dev/null && python3 -c 'import capstone' 2> /dev/null; then step a64a2w tests/a64a2w/run.sh; else echo "skip  a64a2w: no clang with its AArch64 and wasm32 targets, ld.lld, wasm-ld, node or python3's capstone"; fi ;;
  a64hyb) if clang -print-targets 2> /dev/null | grep -q aarch64 && clang -print-targets 2> /dev/null | grep -q wasm32 && command -v ld.lld > /dev/null && command -v wasm-ld > /dev/null && command -v llvm-nm > /dev/null && command -v "${NODE:-node}" > /dev/null && python3 -c 'import capstone' 2> /dev/null; then step a64hyb tests/a64hyb/run.sh; else echo "skip  a64hyb: no clang with its AArch64 and wasm32 targets, ld.lld, wasm-ld, llvm-nm, node or python3's capstone"; fi ;;
  a64live) if clang -print-targets 2> /dev/null | grep -q aarch64 && clang -print-targets 2> /dev/null | grep -q wasm32 && command -v ld.lld > /dev/null && command -v wasm-ld > /dev/null && command -v "${NODE:-node}" > /dev/null && python3 -c 'import capstone' 2> /dev/null; then
    if can a64live tests/a64live/run.sh; then step a64live tests/a64live/run.sh; fi
  else echo "skip  a64live: no clang with its AArch64 and wasm32 targets, ld.lld, wasm-ld, node or python3's capstone"; fi ;;
  calls)  if [ -x "$MINGW/bin/i686-w64-mingw32-clang++" ]; then step calls calls; else echo "skip  calls: no llvm-mingw in MINGW=$MINGW"; fi ;;
  memgrow) if [ -d "$MINGW" ]; then step memgrow memgrow; else echo "skip  memgrow: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  win32)  LINES_SHOWN=7 step win32 win32 ;;
  win32sdl) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then step win32sdl win32sdl; else echo "skip  win32sdl: no llvm-mingw (tools/setup-toolchain.sh mingw)"; fi ;;
  desktop32) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then LINES_SHOWN=2 step desktop32 desktop32; else echo "skip  desktop32: no llvm-mingw (tools/setup-toolchain.sh mingw)"; fi ;;
  win32api) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then LINES_SHOWN=5 step win32api win32api; else echo "skip  win32api: no llvm-mingw (tools/setup-toolchain.sh mingw)"; fi ;;
  win64)  step win64 win64 ;;
  seh32)  if [ -x "$MINGW/bin/clang" ] && [ -x "$MINGW/bin/lld-link" ]; then LINES_SHOWN=3 step seh32 seh32; else echo "skip  seh32: no llvm-mingw in MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  seh32dll) if [ -f "$VC110/msvcr110.dll" ] && [ -f "$VC110/msvcp110.dll" ]; then LINES_SHOWN=4 step seh32dll seh32dll; else echo "skip  seh32dll: no msvcr110.dll and msvcp110.dll in VC110=$VC110 (the x86 files of Microsoft's Visual C++ 2012 redistributable: not ours to ship)"; fi ;;
  unreal64) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then step unreal64 unreal64; else echo "skip  unreal64: no llvm-mingw (tools/setup-toolchain.sh mingw)"; fi ;;
  win64api) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then LINES_SHOWN=2 step win64api win64api; else echo "skip  win64api: no llvm-mingw (tools/setup-toolchain.sh mingw)"; fi ;;
  vfs)    if can vfs tests/vfs/run.sh; then step vfs tests/vfs/run.sh; fi ;;
  win64libs) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then step win64libs win64libs; else echo "skip  win64libs: no llvm-mingw (tools/setup-toolchain.sh mingw)"; fi ;;
  ucrt)   if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then LINES_SHOWN=5 step ucrt ucrt; else echo "skip  ucrt: no llvm-mingw (tools/setup-toolchain.sh mingw)"; fi ;;
  dos)    step dos bash tests/dos.sh ;;
  dos16)  step dos16 bash tests/dos16.sh ;;
  atari2600) step atari2600 bash tests/atari2600.sh ;;
  atari800xl) step atari800xl bash tests/atari800xl.sh ;;
  montezuma800xl) if [ -f "${MONTEZUMA_800XL_ROM:-}" ]; then LINES_SHOWN=2 step montezuma800xl bash tests/gfx/montezuma800xl.sh; else echo "skip  montezuma800xl: no cartridge at MONTEZUMA_800XL_ROM"; fi ;;
  avx)    if [ -x "$MUSL/bin/musl-gcc" ]; then step avx tests/avx.sh; else echo "skip  avx: no musl in MUSL=$MUSL (tools/setup-toolchain.sh musl)"; fi ;;
  linux)  if [ -x "$MUSL/bin/musl-gcc" ]; then LINES_SHOWN=2 step linux linux; else echo "skip  linux: no musl in MUSL=$MUSL (tools/setup-toolchain.sh musl)"; fi ;;
  cowsay) if [ -x out/cowsay/root/usr/bin/perl ]; then step cowsay cowsay; else echo "skip  cowsay: out/cowsay/root is not built (tools/build-cowsay.sh)"; fi ;;
  neofetch) if [ -x out/neofetch/root/bin/bash ]; then step neofetch neofetch; else echo "skip  neofetch: out/neofetch/root is not built (tools/build-neofetch.sh)"; fi ;;
  expocounter) if [ ! -f out/expo-counter/root/assets/index.android.bundle ]; then echo "skip  expocounter: out/expo-counter/root is not built (tools/build-expo-counter.sh)"
          elif [ ! -f "${PISCO_HERMES:-${TOOLS:-$HOME/tools}/hermes-$(awk '$0 == "[hermes]" {on = 1} on && $1 == "version" {gsub(/"/, "", $3); print $3; exit}' packaging/toolchain.lock)}/lib/libhermesvmlean_a.a" ]; then echo "skip  expocounter: Hermes is not built (tools/setup-toolchain.sh hermes)"
          else LINES_SHOWN=4 step expocounter expocounter; fi ;;
  dotnet) if can dotnet tests/dotnet.sh; then step dotnet tests/dotnet.sh fixture; fi ;;
  hammerwatch) if [ -f "${HAMMERWATCH_DIR:=${PISCO_STEAM:-$HOME/.steam/steam}/steamapps/common/Hammerwatch}/Hammerwatch.exe" ]; then export HAMMERWATCH_DIR; step hammerwatch tests/dotnet.sh game; else echo "skip  hammerwatch: the game is not at HAMMERWATCH_DIR=$HAMMERWATCH_DIR"; fi ;;
  fastfetch) if [ -x out/fastfetch/fastfetch ]; then step fastfetch fastfetch; else echo "skip  fastfetch: out/fastfetch/fastfetch is not built (tools/build-fastfetch.sh)"; fi ;;
  saves)  if [ ! -f out/npm/node_modules/agentfs-sdk/dist/index_node.js ]; then echo "skip  saves: no AgentFS SDK in out/npm (tools/setup-agentfs.sh)"
          elif [ -d "${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}" ]; then LINES_SHOWN=2 step saves tests/saves.sh; else echo "skip  saves: no llvm-mingw for fixtures/saves (tools/setup-toolchain.sh mingw)"; fi ;;
  chrome) LINES_SHOWN=6 step chrome chrome ;;
  web)    LINES_SHOWN=8 step web tests/web.sh ;;
  opfsplay) LINES_SHOWN=5 step opfsplay node tests/opfsplay.mjs ;;
  storetab) LINES_SHOWN=3 step storetab tests/storetab.sh ;;
  montezuma2600) if [ ! -f "${MONTEZUMA_2600_ROM:-$HOME/games/montezuma_revenge.bin}" ]; then echo "skip  montezuma2600: no ROM at MONTEZUMA_2600_ROM=${MONTEZUMA_2600_ROM:-$HOME/games/montezuma_revenge.bin}"
          elif ! "$HOME/tools/ale-venv/bin/python" -c 'import ale_py' 2> /dev/null; then echo "skip  montezuma2600: no Stella (tools/setup-toolchain.sh stella)"
          else LINES_SHOWN=8 step montezuma2600 montezuma2600; fi ;;
  stockfish) if [ -f "$SF_ZIP" ]; then step stockfish stockfish; else echo "skip  stockfish: no release zip at SF_ZIP=$SF_ZIP"; fi ;;
  ps5raymarch) if [ -f "$PS5_ZIP" ]; then step ps5raymarch ps5raymarch; else echo "skip  ps5raymarch: no v1.4 zip at PS5_ZIP=$PS5_ZIP (tools/build-ps5-raymarch.sh downloads it)"; fi ;;
  postal) if [ ! -f "$POSTAL/POSTAL.INI" ]; then echo "skip  postal: no POSTAL.INI in POSTAL=$POSTAL (Steam's folder of the game, app 232770)"
          elif [ ! -x "$MINGW/bin/i686-w64-mingw32-clang++" ]; then echo "skip  postal: no llvm-mingw (tools/setup-toolchain.sh mingw)"
          else step postal postal; fi ;;
  daggerfall) if [ -f "$DAGGER/FALL.EXE" ]; then step daggerfall daggerfall; else echo "skip  daggerfall: no FALL.EXE in DAGGER=$DAGGER (Steam's DAGGER folder)"; fi ;;
  arena) if [ -f "$ARENA/ACD.EXE" ]; then step arena arena; else echo "skip  arena: no ACD.EXE in ARENA=$ARENA (Steam's ARENA folder)"; fi ;;
  nam)    if [ -f "$NAM/NAM.EXE" ]; then step nam nam; else echo "skip  nam: no NAM.EXE in NAM=$NAM (Steam's NAM folder)"; fi ;;
  duke)   if [ -f "$DUKE/DUKE3D.EXE" ]; then step duke duke; else echo "skip  duke: no DUKE3D.EXE in DUKE=$DUKE (gameroot/classic of Steam's Megaton Edition)"; fi ;;
  nd)     if [ -f "$ND/Narbacular Drop.exe" ]; then LINES_SHOWN=3 step nd nd; else echo "skip  nd: the game is not installed (ND=$ND)"; fi ;;
  ffp)    if command -v naga > /dev/null; then step ffp tests/gfx/d3d9-ffp.sh; else echo "skip  ffp: naga is not installed (tools/setup-toolchain.sh naga)"; fi ;;
  dxbc)   if [ ! -f "${EZ_ZIP:-$HOME/games/ezEngine.Release.26.9.0.zip}" ]; then echo "skip  dxbc: no ezEngine release at EZ_ZIP=${EZ_ZIP:-$HOME/games/ezEngine.Release.26.9.0.zip}"
          elif ! command -v naga > /dev/null; then echo "skip  dxbc: naga is not installed (tools/setup-toolchain.sh naga)"
          elif [ ! -x "${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  dxbc: no llvm-mingw (tools/setup-toolchain.sh mingw)"
          else LINES_SHOWN=5 step dxbc tests/dxbc.sh; fi ;;
  dxbcdiff) LINES_SHOWN=2 step dxbcdiff tests/dxbcdiff.sh ;;
  dxbcgame) if [ -n "${DXBC_GAME:-}" ] && [ -e "$DXBC_GAME" ]; then LINES_SHOWN=2 step dxbcgame tests/dxbcgame.sh "$DXBC_GAME"; else echo "skip  dxbcgame: no game shaders at DXBC_GAME=${DXBC_GAME:-}"; fi ;;
  sm)     if command -v naga > /dev/null; then step sm tests/gfx/d3d9-sm.sh ${SM_CAPTURED:+$SM_CAPTURED/*}; else echo "skip  sm: naga is not installed (tools/setup-toolchain.sh naga)"; fi ;;
  gdi)    LINES_SHOWN=5 step gdi gdi ;;
  d3dreflect) step d3dreflect d3dreflect ;;
  debugrun) step debugrun node tests/debug-run.mjs ;;
  debugsend) step debugsend timeout 180 node tests/debug-send.mjs ;;
  debugkit) step debugkit timeout 180 node tests/debug-kit.mjs ;;
  debugpage) step debugpage timeout 120 node tests/debug-page.mjs ;;
  changelog) step changelog node tools/changelog.mjs ;;
  proofs) if [ -d "${PROOFS_TOOLS:-$HOME/tools/proofs}" ]; then LINES_SHOWN=8 step proofs tools/proofs/run.sh; else echo "skip  proofs: no provers in ${PROOFS_TOOLS:-$HOME/tools/proofs} (tools/proofs/setup.sh)"; fi ;;
  spirv)  LINES_SHOWN=2 step spirv node tests/spirv.mjs ;;
  spirvinline) step spirvinline node tests/spirv-inline.mjs ;;
  copied) step copied node tests/copied.mjs ;;
  dxil)   step dxil node tests/dxil.mjs ;;
  dxil-wasm) step dxil-wasm node tests/dxil-wasm.mjs ;;
  shadow) step shadow node tests/shadow.mjs ;;
  sent) step sent node tests/sent.mjs ;;
  explicit) step explicit node tests/explicit.mjs ;;
  uavclear) step uavclear node tests/uavclear.mjs ;;
  viewplaces) step viewplaces node tests/viewplaces.mjs ;;
  pipelines) step pipelines node tests/pipelines.mjs ;;
  viewformats) step viewformats node tests/view-formats.mjs ;;
  refresh) step refresh node tests/refresh.mjs ;;
  uploads) step uploads node tests/uploads.mjs ;;
  answer-blocks) step answer-blocks node tests/answer-blocks.mjs ;;
  explicitdraws) step explicitdraws node tests/explicit-draws.mjs ;;
  badgroup) step badgroup node tests/bad-group.mjs ;;
  folded) step folded node tests/folded.mjs ;;
  d3dx)   if [ -f "$D3DX_DLL" ]; then step d3dx d3dx; else echo "skip  d3dx: no d3dx9_35.dll in D3DX_DLL=$D3DX_DLL (Tag's installer has one)"; fi ;;
  ndgfx)  if [ -f "$ND/Narbacular Drop.exe" ]; then LINES_SHOWN=16 ND=$ND step ndgfx tests/gfx/nd.sh; else echo "skip  ndgfx: the game is not installed (ND=$ND)"; fi ;;
  ndplay) if [ -f "$ND/Narbacular Drop.exe" ]; then LINES_SHOWN=16 ND=$ND step ndplay tests/gfx/ndplay.sh; else echo "skip  ndplay: the game is not installed (ND=$ND)"; fi ;;
  steam64) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then MINGW=$MINGW step steam64 tests/steam64.sh; else echo "skip  steam64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  winchild) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then MINGW=$MINGW step winchild tests/winchild.sh; else echo "skip  winchild: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  steam)  if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then LINES_SHOWN=3 MINGW=$MINGW step steam tests/steam.sh; else echo "skip  steam: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  vc2010) if can vc2010 tests/vc2010.sh; then step vc2010 tests/vc2010.sh; fi ;;
  galaxy) if can galaxy tests/galaxy.sh; then LINES_SHOWN=5 step galaxy tests/galaxy.sh; fi ;;
  galaxyown) if can galaxyown tests/galaxy-own.sh; then MINGW=$MINGW step galaxyown tests/galaxy-own.sh; fi ;;
  tag)    if [ -f "${TAG_SETUP:-$HOME/games/Tag_setup.exe}" ]; then LINES_SHOWN=10 step tag tests/gfx/tag.sh; else echo "skip  tag: no installer at TAG_SETUP=${TAG_SETUP:-$HOME/games/Tag_setup.exe}"; fi ;;
  tagplay) if [ -f out/img-tag/index.json ]; then LINES_SHOWN=4 step tagplay tests/gfx/tagplay.sh; else echo "skip  tagplay: out/img-tag is not built (the tag step builds it)"; fi ;;
  doom)   LINES_SHOWN=4 step doom tests/gfx/doom.sh ;;
  doominput) LINES_SHOWN=4 IN_CHROME=1 step doominput tests/gfx/doominput.sh ;;
  st)     if [ ! -f "$REDIST/vcruntime140.dll" ]; then echo "skip  st: no MSVC runtime DLLs in REDIST=$REDIST"
          elif [ ! -f out/gdk-samples/local/SimpleTriangleDesktop.exe ]; then echo "skip  st: out/gdk-samples/local is not built (tools/build-gdk-sample.sh)"
          elif [ ! -f fixtures/msvc/eh.exe ]; then echo "skip  st: fixtures/msvc/eh.exe is not built (the build step, with clang-cl)"
          else LINES_SHOWN=4 step st tests/gfx/st.sh; fi ;;
  pbr)    if [ ! -f "$REDIST/vcruntime140.dll" ]; then echo "skip  pbr: no MSVC runtime DLLs in REDIST=$REDIST"
          elif [ ! -f out/gdk-samples/pbr-local/SimplePBR.exe ] && [ ! -d "$WINSDK/xwin" ]; then echo "skip  pbr: the sample is not built and there are no SDKs to build it in WINSDK=$WINSDK"
          else LINES_SHOWN=3 step pbr tests/gfx/pbr.sh; fi ;;
  images) LINES_SHOWN=9 step images tests/images.sh ;;
  bioshock) if [ -f "${BIOSHOCK_DIR:-$HOME/games/bioshock-remastered}/Build/Final/BioshockHD.exe" ]; then LINES_SHOWN=3 step bioshock tests/gfx/bioshock.sh; else echo "skip  bioshock: no installed game at BIOSHOCK_DIR=${BIOSHOCK_DIR:-$HOME/games/bioshock-remastered}"; fi ;;
  luftrausers) if can luftrausers tests/gfx/luftrausers.sh; then step luftrausers tests/gfx/luftrausers.sh; fi ;;
  crimsonland) if [ -f "${CRIMSONLAND_DIR:-$HOME/games/crimsonland}/Crimsonland.exe" ]; then step crimsonland tests/gfx/crimsonland.sh; else echo "skip  crimsonland: no installed game at CRIMSONLAND_DIR=${CRIMSONLAND_DIR:-$HOME/games/crimsonland}"; fi ;;
  strife) if [ -f "${STRIFE_DIR:-$HOME/games/strife}/bin/strife.exe" ]; then step strife tests/gfx/strife.sh; else echo "skip  strife: no installed game at STRIFE_DIR=${STRIFE_DIR:-$HOME/games/strife}"; fi ;;
  rottr) if [ -f "${ROTTR_DIR:-$HOME/games/rise-of-the-tomb-raider}/ROTTR.exe" ]; then step rottr tests/gfx/rottr.sh; else echo "skip  rottr: no installed game at ROTTR_DIR=${ROTTR_DIR:-$HOME/games/rise-of-the-tomb-raider}"; fi ;;
  sottr) if [ -f "${SOTTR_DIR:-$HOME/games/shadow-of-the-tomb-raider}/SOTTR.exe" ]; then step sottr tests/gfx/sottr.sh; else echo "skip  sottr: no installed game at SOTTR_DIR=${SOTTR_DIR:-$HOME/games/shadow-of-the-tomb-raider}"; fi ;;
  mohaa)  if [ -f "${MOHAA_ZIP:-$HOME/games/mohaaspdemo.zip}" ]; then LINES_SHOWN=4 step mohaa tests/gfx/mohaa.sh; else echo "skip  mohaa: no download at MOHAA_ZIP=${MOHAA_ZIP:-$HOME/games/mohaaspdemo.zip}"; fi ;;
  prey)   if [ -f "${PREY_DIR:-$HOME/games/Prey}/prey.exe" ]; then step prey tests/gfx/prey.sh prey; else echo "skip  prey: no installed game at PREY_DIR=${PREY_DIR:-$HOME/games/Prey}"; fi ;;
  vvvvvv) if [ -f "${VVVVVV_DIR:-$HOME/games/VVVVVV}/VVVVVV.exe" ]; then step vvvvvv tests/gfx/vvvvvv.sh; else echo "skip  vvvvvv: no installed game at VVVVVV_DIR=${VVVVVV_DIR:-$HOME/games/VVVVVV}"; fi ;;
  preydemo) if [ -f "${PREY_DEMO:-$HOME/games/prey_demo.exe}" ]; then step preydemo tests/gfx/prey.sh prey-demo; else echo "skip  preydemo: no download at PREY_DEMO=${PREY_DEMO:-$HOME/games/prey_demo.exe}"; fi ;;
  mohaagfx) if [ -f out/img-mohaa/index.json ]; then LINES_SHOWN=5 step mohaagfx tests/gfx/mohaa-chrome.sh; else echo "skip  mohaagfx: out/img-mohaa is not built (the mohaa step builds it)"; fi ;;
  glffp)  if command -v naga > /dev/null; then step glffp tests/gfx/gl-ffp.sh; else echo "skip  glffp: naga is not installed (tools/setup-toolchain.sh naga)"; fi ;;
  glarb)  if command -v naga > /dev/null; then step glarb tests/gfx/gl-arb.sh; else echo "skip  glarb: naga is not installed (tools/setup-toolchain.sh naga)"; fi ;;
  glglsl32) if command -v naga > /dev/null; then step glglsl32 tests/gfx/gl-glsl-x86.sh; else echo "skip  glglsl32: naga is not installed (tools/setup-toolchain.sh naga)"; fi ;;
  glglsl64) if command -v naga > /dev/null; then step glglsl64 tests/gfx/gl-glsl64.sh; else echo "skip  glglsl64: naga is not installed (tools/setup-toolchain.sh naga)"; fi ;;
  opengl64) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  opengl64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=5 step opengl64 tests/gfx/opengl64.sh; fi ;;
  desire) if [ -f out/img-desire/index.json ]; then LINES_SHOWN=12 step desire tests/gfx/desire.sh; else echo "skip  desire: out/img-desire is not built (the desireplay step builds it)"; fi ;;
  desireplay) if [ ! -f "${DESIRE_ZIP:-$HOME/games/DESI-Re-v0.1-Windows-x64.zip}" ]; then echo "skip  desireplay: no zip at DESIRE_ZIP=${DESIRE_ZIP:-$HOME/games/DESI-Re-v0.1-Windows-x64.zip}"
          elif [ ! -f "$REDIST/vcruntime140.dll" ]; then echo "skip  desireplay: no MSVC runtime DLLs in REDIST=$REDIST"
          else LINES_SHOWN=4 step desireplay tests/gfx/desireplay.sh; fi ;;
  d3d11)  if [ ! -f "${D3DCOMPILER:=$HOME/oracle/ez/ezEngine.Release.26.9.0/Output/Bin/WinVs2026Dev64/d3dcompiler_47.dll}" ]; then echo "skip  d3d11: no d3dcompiler_47.dll at D3DCOMPILER=$D3DCOMPILER (ezEngine's release has it)"
          elif [ ! -x "${WINE_HOME:-$HOME/opt/wine-11.22-amd64-wow64}/bin/wine" ]; then echo "skip  d3d11: no Wine (tools/oracle-wine/setup.sh)"
          else export D3DCOMPILER; LINES_SHOWN=4 step d3d11 tests/gfx/d3d11.sh; fi ;;
  d3d11w64) if [ ! -f "${D3DCOMPILER:=$HOME/oracle/ez/ezEngine.Release.26.9.0/Output/Bin/WinVs2026Dev64/d3dcompiler_47.dll}" ]; then echo "skip  d3d11w64: no d3dcompiler_47.dll at D3DCOMPILER=$D3DCOMPILER (ezEngine's release has it)"
          elif [ ! -x "${WINE_HOME:-$HOME/opt/wine-11.22-amd64-wow64}/bin/wine" ]; then echo "skip  d3d11w64: no Wine (tools/oracle-wine/setup.sh)"
          elif [ ! -d "${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34.1}" ]; then echo "skip  d3d11w64: no wasm64 C library (tools/setup-toolchain.sh wasm64)"
          else export D3DCOMPILER; D3D11_WIDTH=wasm64 LINES_SHOWN=5 step d3d11w64 tests/gfx/d3d11.sh; fi ;;
  d3d11x86) if [ ! -f "${D3DCOMPILER:=$HOME/oracle/ez/ezEngine.Release.26.9.0/Output/Bin/WinVs2026Dev64/d3dcompiler_47.dll}" ]; then echo "skip  d3d11x86: no d3dcompiler_47.dll at D3DCOMPILER=$D3DCOMPILER (ezEngine's release has it)"
          elif [ ! -x "${WINE_HOME:-$HOME/opt/wine-11.22-amd64-wow64}/bin/wine" ]; then echo "skip  d3d11x86: no Wine (tools/oracle-wine/setup.sh)"
          else export D3DCOMPILER; D3D11_ARCH=i686 LINES_SHOWN=4 step d3d11x86 tests/gfx/d3d11.sh; fi ;;
  d3d11many) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11many: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11MANY_PARTS=node LINES_SHOWN=5 step d3d11many tests/gfx/d3d11-many.sh; fi ;;
  d3d11formats) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11formats: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11FORMATS_PARTS=node LINES_SHOWN=3 step d3d11formats tests/gfx/d3d11-formats.sh; fi ;;
  d3d11formatsgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11formatsgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11FORMATS_PARTS=chrome LINES_SHOWN=3 step d3d11formatsgfx tests/gfx/d3d11-formats.sh; fi ;;
  d3d11draws) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11draws: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11DRAWS_PARTS=node LINES_SHOWN=3 step d3d11draws tests/gfx/d3d11-draws.sh; fi ;;
  d3d11drawsgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11drawsgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11DRAWS_PARTS=chrome LINES_SHOWN=4 step d3d11drawsgfx tests/gfx/d3d11-draws.sh; fi ;;
  d3d11manygfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11manygfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11MANY_PARTS=chrome LINES_SHOWN=5 step d3d11manygfx tests/gfx/d3d11-many.sh; fi ;;
  d3d11pools) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11pools: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11POOLS_PARTS=node LINES_SHOWN=5 step d3d11pools tests/gfx/d3d11-pools.sh; fi ;;
  d3d11poolsgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11poolsgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11POOLS_PARTS=chrome LINES_SHOWN=5 step d3d11poolsgfx tests/gfx/d3d11-pools.sh; fi ;;
  d3d11cbs) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11cbs: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11CBS_PARTS=node LINES_SHOWN=5 step d3d11cbs tests/gfx/d3d11-cbs.sh; fi ;;
  d3d11cbsgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11cbsgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11CBS_PARTS=chrome LINES_SHOWN=5 step d3d11cbsgfx tests/gfx/d3d11-cbs.sh; fi ;;
  d3d12) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d12: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D12_PARTS=node LINES_SHOWN=3 step d3d12 tests/gfx/d3d12.sh; fi ;;
  d3d12gfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d12gfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D12_PARTS=chrome LINES_SHOWN=3 step d3d12gfx tests/gfx/d3d12.sh; fi ;;
  d3d11early) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11early: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11EARLY_PARTS=node LINES_SHOWN=2 step d3d11early tests/gfx/d3d11-early.sh; fi ;;
  d3d11earlygfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11earlygfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11EARLY_PARTS=chrome LINES_SHOWN=2 step d3d11earlygfx tests/gfx/d3d11-early.sh; fi ;;
  d3d11typed) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11typed: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11TYPED_PARTS=node LINES_SHOWN=2 step d3d11typed tests/gfx/d3d11-typed.sh; fi ;;
  d3d11typedgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11typedgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11TYPED_PARTS=chrome LINES_SHOWN=2 step d3d11typedgfx tests/gfx/d3d11-typed.sh; fi ;;
  uploadsgfx) step uploadsgfx tests/gfx/uploads.sh ;;
  floatscangfx) LINES_SHOWN=2 step floatscangfx tests/gfx/floatscan.sh ;;
  d3d11numbers) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11numbers: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11NUMBERS_PARTS=node LINES_SHOWN=2 step d3d11numbers tests/gfx/d3d11-numbers.sh; fi ;;
  d3d11numbersgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11numbersgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11NUMBERS_PARTS=chrome LINES_SHOWN=2 step d3d11numbersgfx tests/gfx/d3d11-numbers.sh; fi ;;
  d3d11points) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11points: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11POINTS_PARTS=node LINES_SHOWN=2 step d3d11points tests/gfx/d3d11-points.sh; fi ;;
  d3d11pointsgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11pointsgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11POINTS_PARTS=chrome LINES_SHOWN=2 step d3d11pointsgfx tests/gfx/d3d11-points.sh; fi ;;
  d3d11layers) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11layers: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11LAYERS_PARTS=node LINES_SHOWN=2 step d3d11layers tests/gfx/d3d11-layers.sh; fi ;;
  d3d11layersgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11layersgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11LAYERS_PARTS=chrome LINES_SHOWN=3 step d3d11layersgfx tests/gfx/d3d11-layers.sh; fi ;;
  d3d11geometry) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11geometry: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11GEOMETRY_PARTS=node LINES_SHOWN=2 step d3d11geometry tests/gfx/d3d11-geometry.sh; fi ;;
  d3d11geometrygfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11geometrygfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11GEOMETRY_PARTS=chrome LINES_SHOWN=3 step d3d11geometrygfx tests/gfx/d3d11-geometry.sh; fi ;;
  d3d11writes) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11writes: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11WRITES_PARTS=node LINES_SHOWN=2 step d3d11writes tests/gfx/d3d11-writes.sh; fi ;;
  d3d11writesgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11writesgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11WRITES_PARTS=chrome LINES_SHOWN=2 step d3d11writesgfx tests/gfx/d3d11-writes.sh; fi ;;
  d3d11targetless) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11targetless: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11TARGETLESS_PARTS=node LINES_SHOWN=2 step d3d11targetless tests/gfx/d3d11-targetless.sh; fi ;;
  d3d11targetlessgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11targetlessgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11TARGETLESS_PARTS=chrome LINES_SHOWN=2 step d3d11targetlessgfx tests/gfx/d3d11-targetless.sh; fi ;;
  d3d11alike) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11alike: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11ALIKE_PARTS=node LINES_SHOWN=2 step d3d11alike tests/gfx/d3d11-alike.sh; fi ;;
  d3d11alikegfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11alikegfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11ALIKE_PARTS=chrome LINES_SHOWN=2 step d3d11alikegfx tests/gfx/d3d11-alike.sh; fi ;;
  d3d11copies) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11copies: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11COPIES_PARTS=node LINES_SHOWN=2 step d3d11copies tests/gfx/d3d11-copies.sh; fi ;;
  d3d11copiesgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11copiesgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11COPIES_PARTS=chrome LINES_SHOWN=2 step d3d11copiesgfx tests/gfx/d3d11-copies.sh; fi ;;
  d3d11views) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11views: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11VIEWS_PARTS=node LINES_SHOWN=2 step d3d11views tests/gfx/d3d11-views.sh; fi ;;
  d3d11viewsgfx) if [ ! -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  d3d11viewsgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11VIEWS_PARTS=chrome LINES_SHOWN=2 step d3d11viewsgfx tests/gfx/d3d11-views.sh; fi ;;
  d3d11queries) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11queries: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11QUERIES_PARTS=node LINES_SHOWN=8 step d3d11queries tests/gfx/d3d11-queries.sh; fi ;;
  d3d11queriesgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11queriesgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11QUERIES_PARTS=chrome LINES_SHOWN=6 step d3d11queriesgfx tests/gfx/d3d11-queries.sh; fi ;;
  devicelostgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  devicelostgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=5 step devicelostgfx tests/gfx/device-lost.sh; fi ;;
  d3d11times) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11times: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11TIMES_PARTS=node LINES_SHOWN=8 step d3d11times tests/gfx/d3d11-times.sh; fi ;;
  d3d11timesgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11timesgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11TIMES_PARTS=chrome LINES_SHOWN=4 step d3d11timesgfx tests/gfx/d3d11-times.sh; fi ;;
  d3d11pipes) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11pipes: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11PIPES_PARTS=node LINES_SHOWN=2 step d3d11pipes tests/gfx/d3d11-pipes.sh; fi ;;
  d3d11pipesgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d11pipesgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW D3D11PIPES_PARTS=chrome LINES_SHOWN=4 step d3d11pipesgfx tests/gfx/d3d11-pipes.sh; fi ;;
  gpureplay) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  gpureplay: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW GPU_REPLAY_PARTS=node LINES_SHOWN=5 step gpureplay tests/gfx/gpu-replay.sh; fi ;;
  drawcost) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  drawcost: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=10 step drawcost bash tests/drawcost/run.sh; fi ;;
  gpureplaygfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  gpureplaygfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW GPU_REPLAY_PARTS=chrome LINES_SHOWN=5 step gpureplaygfx tests/gfx/gpu-replay.sh; fi ;;
  vulkan) if MINGW=$MINGW can vulkan fixtures/vulkan/build.sh; then MINGW=$MINGW LINES_SHOWN=2 step vulkan tests/gfx/vulkan.sh; fi ;;
  rays) if MINGW=$MINGW can rays fixtures/vulkan/build.sh; then MINGW=$MINGW LINES_SHOWN=2 step rays tests/gfx/rays.sh; fi ;;
  window) if MINGW=$MINGW can window fixtures/vulkan/build.sh; then MINGW=$MINGW LINES_SHOWN=2 step window tests/gfx/window.sh; fi ;;
  vulkanw64) if ! MINGW=$MINGW can vulkanw64 fixtures/vulkan/build.sh; then :
          elif [ ! -d "${WASM64_SYSROOT:-$HOME/tools/wasm64-sysroot-34.1}" ]; then echo "skip  vulkanw64: no wasm64 C library (tools/setup-toolchain.sh wasm64)"
          else MINGW=$MINGW VULKAN_WIDTH=wasm64 LINES_SHOWN=2 step vulkanw64 tests/gfx/vulkan.sh; fi ;;
  rtshaders) if [ ! -f "${EZ_ZIP:-$HOME/games/ezEngine.Release.26.9.0.zip}" ]; then echo "skip  rtshaders: no ezEngine release at EZ_ZIP=${EZ_ZIP:-$HOME/games/ezEngine.Release.26.9.0.zip}"
          elif [ ! -x "${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}/bin/x86_64-w64-mingw32-clang" ]; then echo "skip  rtshaders: no llvm-mingw (tools/setup-toolchain.sh mingw)"
          else LINES_SHOWN=4 step rtshaders tests/gfx/runtime-shaders.sh; fi ;;
  opengl) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  opengl: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=5 step opengl tests/gfx/opengl.sh; fi ;;
  fna3d)  if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  fna3d: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          elif [ ! -f "${D3DCOMPILER32:-}" ]; then echo "skip  fna3d: no 32-bit d3dcompiler_47.dll at D3DCOMPILER32=$D3DCOMPILER32 (Microsoft's, not ours to ship$D3DCOMPILER32_WHY)"
          else MINGW=$MINGW LINES_SHOWN=3 step fna3d tests/gfx/fna3d.sh; fi ;;
  picture) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  picture: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=2 step picture tests/gfx/picture.sh; fi ;;
  d3d9pixels) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  d3d9pixels: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=3 step d3d9pixels tests/gfx/d3d9-pixels.sh; fi ;;
  ddraw) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  ddraw: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=3 step ddraw tests/gfx/ddraw.sh; fi ;;
  audio)  step audio tests/audio/run.sh ;;
  wasapi) LINES_SHOWN=3 step wasapi tests/audio/wasapi.sh ;;
  longjmp64) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then MINGW=$MINGW step longjmp64 tests/longjmp64.sh; else echo "skip  longjmp64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  sdl64) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then MINGW=$MINGW step sdl64 tests/sdl64.sh; else echo "skip  sdl64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  xaudio2) if [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ]; then MINGW=$MINGW step xaudio2 tests/audio/xaudio2.sh; else echo "skip  xaudio2: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  soundreturn) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then MINGW=$MINGW step soundreturn tests/audio/after-return.sh; else echo "skip  soundreturn: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  ring)   LINES_SHOWN=2 step ring node tests/audio/ring.mjs ;;
  winaudio) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then LINES_SHOWN=5 MINGW=$MINGW step winaudio tests/audio/winaudio.sh; else echo "skip  winaudio: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  xaudio27) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then MINGW=$MINGW step xaudio27 tests/audio/xaudio27.sh; else echo "skip  xaudio27: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  dsound3d) if [ -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then LINES_SHOWN=2 MINGW=$MINGW step dsound3d tests/audio/dsound3d.sh; else echo "skip  dsound3d: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  fmodex) if [ ! -f "$FMODEX_DLL" ]; then echo "skip  fmodex: no fmodex.dll at FMODEX_DLL=$FMODEX_DLL (BioShock Remastered's Build/Final has one)"
          elif [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  fmodex: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else LINES_SHOWN=4 MINGW=$MINGW FMODEX_DLL=$FMODEX_DLL step fmodex tests/audio/fmodex.sh; fi ;;
  rawinput) step rawinput tests/rawinput.sh ;;
  dinput64) if [ -d "$MINGW" ]; then step dinput64 dinput64; else echo "skip  dinput64: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"; fi ;;
  smallcalls) step smallcalls tests/smallcalls.sh ;;
  codepages) step codepages tests/codepages.sh ;;
  steer)  LINES_SHOWN=2 step steer tests/steer.sh ;;
  chromeends)  LINES_SHOWN=6 step chromeends tests/chrome-ends.sh ;;
  clockthreads) step clockthreads tests/clockthreads.sh ;;
  threadsend) step threadsend tests/threads-end.sh ;;
  waits)  if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  waits: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step waits tests/waits.sh; fi ;;
  heaps)  if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  heaps: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step heaps tests/widths.sh heaps "the process heap from eight threads that free each other's blocks: each block's bytes, size and zeroes; threads that end; blocks grown and shrunk"; fi ;;
  slots)  if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  slots: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step slots tests/widths.sh slots "TLS and FLS slots: how many, 0 when allocated again, where the thread's block has them, FlsFree's callback"; fi ;;
  loopback) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  loopback: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step loopback tests/widths.sh loopback "datagrams between a program's own sockets, and arguments with quotes, as Windows answers"; fi ;;
  apcs)   if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  apcs: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step apcs tests/widths.sh apcs "queued calls and the waits that make them, and no service, as Windows answers"; fi ;;
  streams) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  streams: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step streams tests/widths.sh streams "connections between a program's own sockets, names and addresses, as Windows answers"; fi ;;
  pointer) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  pointer: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step pointer tests/pointer.sh; fi ;;
  regions) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  regions: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step regions tests/widths.sh regions "what VirtualAlloc and VirtualFree refuse, and that it changes nothing"; fi ;;
  ioport) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  ioport: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step ioport tests/ioport.sh; fi ;;
  polls)  if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  polls: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW step polls tests/polls.sh; fi ;;
  registrykept) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  registrykept: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW REGISTRY_PARTS=node LINES_SHOWN=3 step registrykept tests/registry-kept.sh; fi ;;
  registrykeptgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  registrykeptgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW REGISTRY_PARTS=chrome LINES_SHOWN=3 step registrykeptgfx tests/registry-kept.sh; fi ;;
  belowroot) if can belowroot tests/below-root.sh; then MINGW=$MINGW step belowroot tests/below-root.sh; fi ;;
  filewaits) if can filewaits tests/file-waits.sh; then LINES_SHOWN=2 MINGW=$MINGW step filewaits tests/file-waits.sh; fi ;;
  userfolders) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  userfolders: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW USERFOLDERS_PARTS=node LINES_SHOWN=3 step userfolders tests/user-folders.sh; fi ;;
  userfoldersgfx) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  userfoldersgfx: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW USERFOLDERS_PARTS=chrome LINES_SHOWN=3 step userfoldersgfx tests/user-folders.sh; fi ;;
  longestframe) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  longestframe: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=4 step longestframe tests/longest-frame.sh; fi ;;
  poolfirst) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  poolfirst: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=5 step poolfirst tests/pool-first.sh; fi ;;
  oneprocessor) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  oneprocessor: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=4 step oneprocessor tests/one-processor.sh; fi ;;
  vsync9) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  vsync9: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=5 step vsync9 tests/gfx/d3d9-interval.sh; fi ;;
  window9) if [ ! -x "$MINGW/bin/i686-w64-mingw32-clang" ]; then echo "skip  window9: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)"
          else MINGW=$MINGW LINES_SHOWN=2 step window9 tests/gfx/d3d9-window.sh; fi ;;
  memory64) LINES_SHOWN=8 step memory64 bash tests/memory64/run.sh ;;
  x64)    if [ -x "${MUSL:-$HOME/tools/musl-1.2.5}/bin/musl-gcc" ]; then LINES_SHOWN=14 step x64 tests/x64.sh; else echo "skip  x64: no musl (tools/setup-toolchain.sh musl)"; fi ;;
  xcl)    if [ -f out/xcltitle-game/xcl_testtitle.exe ]; then LINES_SHOWN=3 step xcl tests/gfx/xcl.sh; else echo "skip  xcl: out/xcltitle-game/xcl_testtitle.exe is not built"; fi ;;
  launcher) if [ ! -d launcher/shell/node_modules ]; then echo "skip  launcher: launcher/shell/node_modules is not there (npm ci in launcher/shell)"
          elif [ -n "${DISPLAY:-}" ] || [ "$(uname)" = Darwin ]; then LINES_SHOWN=2 step launcher node launcher/shell/test/smoke.mjs
          else LINES_SHOWN=2 step launcher xvfb-run -a -s '-screen 0 1600x1000x24' sh -c 'metacity > /dev/null 2>&1 & node launcher/shell/test/smoke.mjs'; fi ;;
  *) echo "unknown step: $s"; fail=1 ;;
esac; done
exit $fail
