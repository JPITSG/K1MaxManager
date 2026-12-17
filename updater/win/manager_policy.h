// SPDX-License-Identifier: MIT
#pragma once
#include "manager_release.h"
#include <string>
#include <tuple>

namespace manager {
inline std::wstring version(const k1_release &r) {
    return std::to_wstring(r.major)+L"."+std::to_wstring(r.minor)+L"."+std::to_wstring(r.patch);
}
inline auto number(const k1_release &r) { return std::make_tuple(r.major,r.minor,r.patch); }
inline unsigned percent(size_t bytes, size_t total) {
    return !total ? 0 : bytes>=total ? 100 : (unsigned)(100ULL*bytes/total);
}
inline bool should_download(const k1_release &current, const k1_release &available, bool automatic,
                            const std::wstring &ignored) {
    if (!automatic) return number(available)>=number(current);
    return number(available)>number(current) && version(available)!=ignored;
}
inline bool valid_id(const std::wstring &id) {
    return id.size()==32 && id.find_first_not_of(L"0123456789abcdef")==std::wstring::npos;
}
inline bool process_id(const std::wstring &s, uint32_t &pid) {
    if (s.empty() || s.size()>10 || s.find_first_not_of(L"0123456789")!=std::wstring::npos) return false;
    uint64_t n=0;
    for (wchar_t c : s) n=n*10+(c-L'0');
    if (!n || n>UINT32_MAX) return false;
    pid=(uint32_t)n;
    return true;
}
} // namespace manager
