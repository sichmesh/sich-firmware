// the two values of include/config.h (or include/board_heltec_v4.h) the phone update reads; the version is set per run
#pragma once
#ifndef FW_VERSION
#define FW_VERSION "2.0.0-beta.13"
#endif
#ifdef SICH_HELTEC_V4
#define FW_FEED_URL "https://flasher.sichmesh.org/firmware/heltec-v4/latest.json"
#else
#define FW_FEED_URL "https://flasher.sichmesh.org/firmware/sich-s3/latest.json"
#endif
