#pragma once
// Third-party API keys. Real keys never go in the repo (it's public): put them in
// include/api_keys.local.h, which .gitignore keeps out, e.g.
//   #define LOGOSTREAM_API_KEY "your-key"
//
// A firmware built with a key saves it on the Puck (NVS key "logo_key"), and one built
// without a key uses that saved key. Reflashing and factory reset keep it, so anyone can
// rebuild the firmware from the repo and the Puck keeps its airline tails. It can also be
// entered on the Customize page (Device > Logostream key).
#if __has_include("api_keys.local.h")
#include "api_keys.local.h"
#endif

// Logostream (https://logostream.dev): airline tail images for the Flighty app.
// Free tier: 20,000 requests/month. The Puck fetches each airline's tail once per boot.
#ifndef LOGOSTREAM_API_KEY
#define LOGOSTREAM_API_KEY ""
#endif
#define LOGOSTREAM_TAIL_URL "https://airlines-api.logostream.dev/airlines/iata/"
