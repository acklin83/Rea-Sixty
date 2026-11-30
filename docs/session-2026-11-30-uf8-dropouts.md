# Session 2026-11-30: UF8 keeps dropping off the bus

## Finding
Not software. The UC1 was daisy-chained behind the UF8. Each dropout started with
the hub inside the UF8 leaving the bus (macOS icdd), taking the UF8 and the UC1
with it in the same millisecond. The UF1 on the same dock kept running.

## Test sequence (all on the Razer dock)
- Chain UF8 + UC1, moved from OWC to Razer: dropped again after 5 min.
- UC1 unplugged, UF8 alone: 30 min clean.
- UC1 on its own port, same angled SSL cable it used on the UF8: 14:46 to 15:35
  clean, including 30 min of REAPER driving both. Before: 10 dropouts in 35 min.

## Decision
UC1 never chained behind the UF8. No code change.

## Side notes
- "Never happens with SSL 360": SSL 360 has not run since 08.11.; in its one
  long run (15.10.) it logged the UC1 as removed five times itself.
- The UC1 also has a known defective LMF gain pot (measured 30.08.). If the UC1
  starts dropping on its own, both go to SSL support.
