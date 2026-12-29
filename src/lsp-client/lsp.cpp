// Without processes in the browser: only the client for a page's server
// (LspClient with a send function).
#ifndef __EMSCRIPTEN__
#include "src/clangversion.cpp"
#include "src/connection.cpp"
#endif
#include "src/lspclient.cpp"
