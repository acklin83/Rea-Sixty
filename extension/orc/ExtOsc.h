#pragma once
//
// ⇨ ORC EXTENSIONS, OSC FOR orc.osc.encode/decode (plan .local-docs/orc-extensions-
// plan.md, section 14, stage 3.4). Pure: bytes in, values out. OSC 1.0 with the
// common additions: i f s b T F N h d. Decoding flattens bundles (TotalMix answers
// in bundles), depth at most 8.

#include <cstdint>
#include <string>
#include <vector>

namespace orc::ext::osc {

struct Arg {
    char        type = 'N';   // i f s b T F N h d
    int64_t     i = 0;        // i, h
    double      f = 0;        // f, d
    std::string s;            // s, b
};

struct Message {
    std::string      address;
    std::string      types;   // without the leading ','
    std::vector<Arg> args;    // one per type
};

// False with `err` when the address does not start with '/' or an argument does
// not fit its type.
bool encode(const Message& m, std::string& out, std::string& err);
// Every message in `data`, bundles opened. False with `err` when broken.
bool decode(const std::string& data, std::vector<Message>& out, std::string& err);

} // namespace orc::ext::osc
