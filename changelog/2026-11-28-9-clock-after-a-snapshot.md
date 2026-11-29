---
title: The clock after a snapshot goes on at the host's pace
---
A snapshot taken by a run fed from a pipe kept that run's virtual clock where it went on: in a terminal or the page,
an idle Linux jumped from timer to timer, and its uptime ran about ten thousand times as fast as the host's time.
The pace of the machine's clock is now the host's that goes on: its environment (`SW_CONSOLE=tty`) is read again, and
its console's input is open until that host says it ended.

- **Not where the snapshot was taken**: a virtual clock's snapshots are often taken in timer code
  (`run_timer_softirq`, `hrtimer_interrupt`), a paced one's at the halt; that was the symptom, not the cause.
- **Checked**: `tests/run.sh snapshot` resumes such a snapshot, taken in timer code, and measures the guest's uptime
  against the host's over 10 s: within 5 %.
