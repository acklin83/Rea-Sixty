// ⇨ WHAT UC1Device ASKS OF ITS HOST, ANSWERED FOR ORC (04.12.2026).
//
// UC1Device counts every knob detent the firmware delivers (Rea-Sixty's detent
// census, defined in main.cpp, armed from Rea-Sixty's settings). ORC has no
// census, so the hook does nothing here and UC1Device stays exactly the file
// Rea-Sixty runs. In ORC_SHARED_SOURCES next to UC1Device.cpp: every ORC target
// and test that builds the device links this too.

void reasixty_uc1KnobCensus(int, int, bool) {}
