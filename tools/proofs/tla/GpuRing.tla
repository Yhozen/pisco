------------------------------ MODULE GpuRing ------------------------------
(* SPDX-License-Identifier: GPL-2.0-or-later

   The GPU ring between the guest's threads and the page (docs/research/formal-verification.md):
   the writer of rt/gpu_ring.c (rt_gpu_rec_begin, rt_gpu_rec_end, rt_gpu_rec_end_quiet, rt_gpu_kick) and the
   reader of web/gpu/ring.js (Ring.run). Each action below is one line of those two files; the comments name it.

   What is modelled: the mutex, the head and tail words, the room test, the GPU_R_WRAP record, the two waits
   (memory.atomic.wait32 on the tail, Atomics.waitAsync on the head) with their notifies, quiet records.
   What is not: what a record holds, the 32-bit wrap of head and tail (GPU_RING_BYTES is a power of two), the
   presents' throttle and the fences (the epoch word), rt_gpu_drain (the same wait as for room, on GPU_H_SETTLED), and that
   word itself: how far guest memory is written, behind the tail or inside the record at it (Ring.mark) while a query's
   counts are on their way (Ring.owe).

   A wait is the atomic "sleep if the word still holds this value": the step that tests and the step that sleeps are
   one action (Park, RPark), as the instruction is. The load before it is another action, so a store may fall between. *)
EXTENDS Naturals, Sequences

CONSTANTS Size,      \* GPU_RING_BYTES, counted in the smallest record
          Lens,      \* the lengths a record may have (rt_gpu_rec_begin stops the program over Size \div 2)
          Records,   \* the records the writers publish in all
          Writers,   \* the guest's threads that write
          Timeouts,  \* TRUE: a wait may also end by its clock (50 ms for room, 1000 ms for the reader)
          Quiet      \* "never": every record ends with a notify (rt_gpu_rec_end);
                     \* "kicked": some end quietly, and rt_gpu_kick follows; "forgotten": and no kick follows

ASSUME /\ Size \in Nat \ {0} /\ Records \in Nat /\ Lens \subseteq (Nat \ {0})
       /\ Timeouts \in BOOLEAN /\ Quiet \in {"never", "kicked", "forgotten"}

VARIABLES head, tail,   \* GPU_H_HEAD, GPU_H_TAIL: bytes published, bytes consumed
          mem,          \* the ring: what record each cell belongs to
          lock,         \* ring_lock's holder
          wpc, len, seen,   \* a writer: where it is, its record's length, the tail it loaded
          owed,         \* a quiet record was published and its kick has not come
          rpc, rhead, rlen, \* the reader: where it is, the head it loaded, the length of the record in hand
          got,          \* the records `handle` was given, in order
          log           \* (for the properties) every record published: id, where, length

vars == <<head, tail, mem, lock, wpc, len, seen, owed, rpc, rhead, rlen, got, log>>

None == "none"
Wrap == 0                \* a GPU_R_WRAP record's id; the others are 1, 2, ... in the order published
Pos(x) == x % Size
Sent == Len(SelectSeq(log, LAMBDA e : e.id # Wrap))

Init == /\ head = 0 /\ tail = 0
        /\ mem = [p \in 0..Size-1 |-> [id |-> Wrap, len |-> 0]]
        /\ lock = None
        /\ wpc = [w \in Writers |-> "idle"] /\ len = [w \in Writers |-> 0] /\ seen = [w \in Writers |-> 0]
        /\ owed = FALSE
        /\ rpc = "read" /\ rhead = 0 /\ rlen = 0
        /\ got = <<>> /\ log = <<>>

(* ---- the writer, rt/gpu_ring.c ---- *)

\* pthread_mutex_lock(&ring_lock), for a record of n
Begin(w) == /\ wpc[w] = "idle" /\ lock = None /\ Sent < Records
            /\ \E n \in Lens : len' = [len EXCEPT ![w] = n]
            /\ lock' = w /\ wpc' = [wpc EXCEPT ![w] = "room"]
            /\ UNCHANGED <<head, tail, mem, seen, owed, rpc, rhead, rlen, got, log>>

\* need = bytes, and the rest of the ring too when the record would cross its end
Need(w) == len[w] + (IF Pos(head) + len[w] > Size THEN Size - Pos(head) ELSE 0)

\* tail = load(TAIL); if (GPU_RING_BYTES - (head - tail) >= need) break;
Room(w) == /\ wpc[w] = "room"
           /\ seen' = [seen EXCEPT ![w] = tail]
           /\ wpc' = [wpc EXCEPT ![w] = IF Size - (head - tail) >= Need(w) THEN "write" ELSE "notify"]
           /\ UNCHANGED <<head, tail, mem, lock, len, owed, rpc, rhead, rlen, got, log>>

\* a notify on the head: the reader wakes if it sleeps
WakeReader == rpc' = IF rpc = "sleep" THEN "read" ELSE rpc

\* notify(HEAD): "records published quietly: the back end may be asleep"
Notify(w) == /\ wpc[w] = "notify" /\ WakeReader
             /\ wpc' = [wpc EXCEPT ![w] = "park"]
             /\ UNCHANGED <<head, tail, mem, lock, len, seen, owed, rhead, rlen, got, log>>

\* wait32(TAIL, tail, 50 ms): asleep only if the tail is still the one loaded
Park(w) == /\ wpc[w] = "park"
           /\ wpc' = [wpc EXCEPT ![w] = IF tail = seen[w] THEN "wait" ELSE "room"]
           /\ UNCHANGED <<head, tail, mem, lock, len, seen, owed, rpc, rhead, rlen, got, log>>

WriterClock(w) == /\ Timeouts /\ wpc[w] = "wait"
                  /\ wpc' = [wpc EXCEPT ![w] = "room"]
                  /\ UNCHANGED <<head, tail, mem, lock, len, seen, owed, rpc, rhead, rlen, got, log>>

\* the record would cross the end: a GPU_R_WRAP record over the rest, and the head stored past it (no notify)
WrapRec(w) == /\ wpc[w] = "write" /\ Pos(head) + len[w] > Size
              /\ LET skip == Size - Pos(head) IN
                   /\ mem' = [p \in 0..Size-1 |-> IF p >= Pos(head) THEN [id |-> Wrap, len |-> skip] ELSE mem[p]]
                   /\ log' = Append(log, [id |-> Wrap, at |-> head, len |-> skip])
                   /\ head' = head + skip
              /\ UNCHANGED <<tail, lock, wpc, len, seen, owed, rpc, rhead, rlen, got>>

\* the record's bytes, written by the caller before the head says they are there
Fill(w) == /\ wpc[w] = "write" /\ Pos(head) + len[w] <= Size
           /\ mem' = [p \in 0..Size-1 |-> IF p >= Pos(head) /\ p < Pos(head) + len[w]
                                            THEN [id |-> Sent + 1, len |-> len[w]] ELSE mem[p]]
           /\ wpc' = [wpc EXCEPT ![w] = "end"]
           /\ UNCHANGED <<head, tail, lock, len, seen, owed, rpc, rhead, rlen, got, log>>

\* rt_gpu_rec_end: store(HEAD), notify(HEAD), unlock.   rt_gpu_rec_end_quiet: store(HEAD), unlock.
End(w, quiet) == /\ wpc[w] = "end"
                 /\ log' = Append(log, [id |-> Sent + 1, at |-> head, len |-> len[w]])
                 /\ head' = head + len[w]
                 /\ IF quiet THEN owed' = (owed \/ Quiet = "kicked") /\ UNCHANGED rpc
                             ELSE WakeReader /\ UNCHANGED owed
                 /\ lock' = None /\ wpc' = [wpc EXCEPT ![w] = "idle"]
                 /\ UNCHANGED <<tail, mem, len, seen, rhead, rlen, got>>

Ends(w) == End(w, FALSE) \/ (Quiet # "never" /\ End(w, TRUE))

\* rt_gpu_kick, after quiet records
Kick == /\ owed /\ owed' = FALSE /\ WakeReader
        /\ UNCHANGED <<head, tail, mem, lock, wpc, len, seen, rhead, rlen, got, log>>

(* ---- the reader, web/gpu/ring.js Ring.run ---- *)

\* head = word(H_HEAD); tail = word(H_TAIL); if (head === tail) ...
Load == /\ rpc = "read" /\ rhead' = head
        /\ rpc' = IF head = tail THEN "park" ELSE "handle"
        /\ UNCHANGED <<head, tail, mem, lock, wpc, len, seen, owed, rlen, got, log>>

\* Atomics.waitAsync(HEAD, head, 1000): asleep only if the head is still the one loaded
RPark == /\ rpc = "park"
         /\ rpc' = IF head = rhead THEN "sleep" ELSE "read"
         /\ UNCHANGED <<head, tail, mem, lock, wpc, len, seen, owed, rhead, rlen, got, log>>

ReaderClock == /\ Timeouts /\ rpc = "sleep" /\ rpc' = "read"
               /\ UNCHANGED <<head, tail, mem, lock, wpc, len, seen, owed, rhead, rlen, got, log>>

\* op and bytes of the record at the tail; if (op !== R_WRAP) await handle(...)
Handle == /\ rpc = "handle"
          /\ LET r == mem[Pos(tail)] IN
               /\ got' = IF r.id = Wrap THEN got ELSE Append(got, r.id)
               /\ rlen' = r.len
          /\ rpc' = "done"
          /\ UNCHANGED <<head, tail, mem, lock, wpc, len, seen, owed, rhead, log>>

\* set(H_TAIL, tail + bytes): the store and its notify; the writers asleep for room wake
Done == /\ rpc = "done"
        /\ tail' = tail + rlen
        /\ wpc' = [w \in Writers |-> IF wpc[w] = "wait" THEN "room" ELSE wpc[w]]
        /\ rpc' = "read"
        /\ UNCHANGED <<head, mem, lock, len, seen, owed, rhead, rlen, got, log>>

\* every record shown: nothing more happens (so that the model checker's "deadlock" is a real one)
Finished == Len(got) = Records /\ UNCHANGED vars

Writer(w) == Begin(w) \/ Room(w) \/ Notify(w) \/ Park(w) \/ WriterClock(w) \/ WrapRec(w) \/ Fill(w) \/ Ends(w)
Reader == Load \/ RPark \/ ReaderClock \/ Handle \/ Done
Next == (\E w \in Writers : Writer(w)) \/ Kick \/ Reader \/ Finished

\* every thread keeps running, a thread that asks for the mutex again and again gets it, an owed kick comes, and a
\* clock fires (there is none when Timeouts is FALSE)
Fair == /\ \A w \in Writers : SF_vars(Begin(w))
        /\ \A w \in Writers : WF_vars(Room(w) \/ Notify(w) \/ Park(w) \/ WriterClock(w) \/ WrapRec(w) \/ Fill(w) \/ Ends(w))
        /\ WF_vars(Kick) /\ WF_vars(Load \/ RPark \/ ReaderClock \/ Handle \/ Done)
Spec == Init /\ [][Next]_vars /\ Fair

(* ---- what must hold ---- *)

\* never more unread bytes than the ring has
Bounded == tail <= head /\ head - tail <= Size

\* a record published and not consumed still has its bytes: the writer never writes over it
Intact == \A i \in 1..Len(log) :
            log[i].at >= tail =>
              \A k \in 0..log[i].len-1 : mem[Pos(log[i].at + k)] = [id |-> log[i].id, len |-> log[i].len]

\* the tail is always at a record's first byte
Aligned == tail = head \/ \E i \in 1..Len(log) : log[i].at = tail

\* `handle` gets every record once, in the order published
InOrder == got = [i \in 1..Len(got) |-> i]

\* every record reaches `handle`
AllShown == <>(Len(got) = Records)
=============================================================================
