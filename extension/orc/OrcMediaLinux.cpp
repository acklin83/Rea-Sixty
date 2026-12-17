// ⇨ THE MEDIA KEYS ON LINUX (plan .local-docs/orc-extensions-plan.md, section 19,
// L6): left out for now, like RME. ORC registers none of them on Linux (Surface.cpp),
// so no picker offers them; these are only here because the header names them.

#include "OrcMedia.h"

namespace orc::media {

void press(Key) {}
void stepSystemVolume(double) {}

} // namespace orc::media
