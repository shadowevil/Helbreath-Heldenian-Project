#pragma once

// Compile-time build switches shared by the client and the server. Include this header in every file that
// tests one of these flags; a file that forgets silently builds with the feature off.

// TESTER_ONLY: the tester menu and its item creator, the Tester* protocol messages and handlers, and the
// relaxed skill-point validation they need. Everything fenced by it is tester-only, never live gameplay.
// Decision d-073: kept in the build behind this one flag, so removing it later is a definition change.
// Comment the line out (or delete it) to build without any tester feature.
#define TESTER_ONLY
