#pragma once
//
// ⇨ ORC EXTENSIONS AS BUILTINS (plan .local-docs/orc-extensions-plan.md, stage 2):
// what the extensions offer for a key, in ORC's key assignment like any builtin.
//
//   ext:<id>:<action>   orc.actions.add, shown as "<extension>: <name>"
//   ext_show:<id>       "Show <extension>": the face on the surface the key is on
//                       (or on every surface it has one, if none there)
//   ext_show_all:<id>   "Show <extension> on all surfaces", only for an extension
//                       with faces on more than one surface (LP11)
//
// ⛔ MAIN THREAD, BEFORE THE SURFACES START. The builtin table has no lock
// (Bindings.cpp, "populated once at startup before the USB"), so this runs right
// after Host::startAll and before orc::Surface::start.

namespace orc::ext {

class Host;
void registerBuiltins(Host& host);

} // namespace orc::ext
