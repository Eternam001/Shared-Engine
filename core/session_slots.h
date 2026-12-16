#pragma once

namespace shared_engine {

constexpr int FIRST_SECONDARY_SESSION = 1;
constexpr int MAX_SECONDARY_SESSIONS = 8;
constexpr int MAX_SESSIONS = MAX_SECONDARY_SESSIONS + 1;
constexpr int UNKNOWN_SESSION = -1;

constexpr bool IsValidSession(int s) { return s >= 0 && s < MAX_SESSIONS; }
constexpr bool IsSecondarySession(int s) { return s >= FIRST_SECONDARY_SESSION && s < MAX_SESSIONS; }
constexpr char SessionLetter(int s) { return IsValidSession(s) ? static_cast<char>('A' + s) : '?'; }

} // namespace shared_engine
