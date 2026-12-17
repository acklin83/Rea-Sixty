//
// Bindings — Phase A implementation. See Bindings.h for the architecture.
//
// JSON is loaded with WDL's wdl_json_parser (already vendored under
// extension/vendor/WDL). Writing is a small hand-written serializer
// since the schema is shallow.
//
// Config path: <REAPER resource path>/rea_sixty/bindings.json
//   macOS:   ~/Library/Application Support/REAPER/rea_sixty/bindings.json
//   Windows: %APPDATA%/REAPER/rea_sixty/bindings.json
//

#include "Bindings.h"
#include "LogPath.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <initializer_list>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <sys/stat.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#endif

#include "BindingsHost.h"   // the questions this file asks outwards
#include "OrcFiles.h"

#include "WDL/jsonparse.h"
#include "JsonTree.h"

#include "KeyMacro.h"

namespace uf8::bindings {

namespace {

// Crash-isolation breadcrumb appended to %TEMP%\rea_sixty_init.log
// (Win) or /tmp/rea_sixty_init.log (POSIX). Defined here so every
// helper in the file can poke at it; kept short on purpose.
inline void crumb_(const char* msg)
{
#ifdef _WIN32
    char tmp[260] = {0};
    char path[260] = {0};
    if (GetTempPathA(260, tmp)) {
        snprintf(path, sizeof(path), "%srea_sixty_init.log", tmp);
    } else {
        std::strcpy(path, "C:\\Windows\\Temp\\rea_sixty_init.log");
    }
    FILE* f = std::fopen(path, "a");
#else
    FILE* f = std::fopen(uf8::logPath("rea_sixty_init.log").c_str(), "a");
#endif
    if (f) { std::fprintf(f, "  bindings:%s\n", msg); std::fclose(f); }
}

// ---- ButtonId <-> snake_case name -----------------------------------------

struct NameEntry {
    ButtonId id;
    const char* name;
};

constexpr NameEntry kNames[] = {
    { ButtonId::BankLeft,    "bank_left"    },
    { ButtonId::BankRight,   "bank_right"   },
    { ButtonId::PageLeft,    "page_left"    },
    { ButtonId::PageRight,   "page_right"   },
    { ButtonId::Layer1,      "layer_1"      },
    { ButtonId::Layer2,      "layer_2"      },
    { ButtonId::Layer3,      "layer_3"      },
    { ButtonId::Quick1,      "quick_1"      },
    { ButtonId::Quick2,      "quick_2"      },
    { ButtonId::Quick3,      "quick_3"      },
    { ButtonId::PluginBtn,   "plugin_btn"   },
    { ButtonId::Flip,        "flip"         },
    { ButtonId::Pan,         "pan"          },
    { ButtonId::Fine,        "fine"         },
    { ButtonId::Btn360,      "btn_360"      },
    { ButtonId::AutoOff,     "auto_off"     },
    { ButtonId::AutoRead,    "auto_read"    },
    { ButtonId::AutoWrite,   "auto_write"   },
    { ButtonId::AutoTrim,    "auto_trim"    },
    { ButtonId::AutoLatch,   "auto_latch"   },
    { ButtonId::AutoTouch,   "auto_touch"   },
    { ButtonId::ZoomUp,      "zoom_up"      },
    { ButtonId::ZoomDown,    "zoom_down"    },
    { ButtonId::ZoomLeft,    "zoom_left"    },
    { ButtonId::ZoomRight,   "zoom_right"   },
    { ButtonId::ZoomCenter,  "zoom_center"  },
    { ButtonId::Nav,         "nav"          },
    { ButtonId::Nudge,       "nudge"        },
    { ButtonId::EncFocus,    "focus"        },
    { ButtonId::ChannelPush, "channel_push" },
    { ButtonId::SendPlugin1, "send_plugin_1" },
    { ButtonId::SendPlugin2, "send_plugin_2" },
    { ButtonId::SendPlugin3, "send_plugin_3" },
    { ButtonId::SendPlugin4, "send_plugin_4" },
    { ButtonId::SendPlugin5, "send_plugin_5" },
    { ButtonId::SendPlugin6, "send_plugin_6" },
    { ButtonId::SendPlugin7, "send_plugin_7" },
    { ButtonId::SendPlugin8, "send_plugin_8" },
    { ButtonId::Channel,     "channel"      },
    { ButtonId::TopSoftKey1, "top_soft_1"   },
    { ButtonId::TopSoftKey2, "top_soft_2"   },
    { ButtonId::TopSoftKey3, "top_soft_3"   },
    { ButtonId::TopSoftKey4, "top_soft_4"   },
    { ButtonId::TopSoftKey5, "top_soft_5"   },
    { ButtonId::TopSoftKey6, "top_soft_6"   },
    { ButtonId::TopSoftKey7, "top_soft_7"   },
    { ButtonId::TopSoftKey8, "top_soft_8"   },
    { ButtonId::VPotBank,      "vpot_bank"      },
    { ButtonId::SoftKey1Bank,  "softkey_bank_1" },
    { ButtonId::SoftKey2Bank,  "softkey_bank_2" },
    { ButtonId::SoftKey3Bank,  "softkey_bank_3" },
    { ButtonId::SoftKey4Bank,  "softkey_bank_4" },
    { ButtonId::SoftKey5Bank,  "softkey_bank_5" },
    { ButtonId::SelectionNorm, "selection_norm" },
    { ButtonId::SelectionRec,  "selection_rec"  },
    { ButtonId::SelectionAuto, "selection_auto" },
    { ButtonId::Uf8Select,     "uf8_select"     },
    { ButtonId::ChannelEncoder, "channel_encoder" },
    { ButtonId::Uc1Encoder1,      "uc1_encoder_1"      },
    { ButtonId::Uc1Encoder2,      "uc1_encoder_2"      },
    { ButtonId::Uc1Encoder2Push,  "uc1_encoder_2_push" },
    { ButtonId::Uc1Magnifier,     "uc1_magnifier"      },
    { ButtonId::Foot1,            "foot_1"             },
    { ButtonId::Foot2,            "foot_2"             },
    { ButtonId::Uc1Btn360,        "uc1_btn_360"        },
    // UF1 buttons (Phase 1).
    { ButtonId::Uf1VpotAbovePush, "uf1_vpot_above_push" },
    { ButtonId::Uf1Vpot1Push,     "uf1_vpot_1_push"     },
    { ButtonId::Uf1Vpot2Push,     "uf1_vpot_2_push"     },
    { ButtonId::Uf1Vpot3Push,     "uf1_vpot_3_push"     },
    { ButtonId::Uf1Vpot4Push,     "uf1_vpot_4_push"     },
    { ButtonId::Uf1ChannelPush,   "uf1_channel_push"    },
    { ButtonId::Uf1ChannelSoftKey,"uf1_channel_softkey" },
    { ButtonId::Uf1DisplaySoft1,  "uf1_display_soft_1"  },
    { ButtonId::Uf1DisplaySoft2,  "uf1_display_soft_2"  },
    { ButtonId::Uf1DisplaySoft3,  "uf1_display_soft_3"  },
    { ButtonId::Uf1DisplaySoft4,  "uf1_display_soft_4"  },
    { ButtonId::Uf1Solo,          "uf1_solo"            },
    { ButtonId::Uf1Cut,           "uf1_cut"             },
    { ButtonId::Uf1Sel,           "uf1_sel"             },
    { ButtonId::Uf1BankLeft,      "uf1_bank_left"       },
    { ButtonId::Uf1FiveToEight,   "uf1_5_to_8"          },
    { ButtonId::Uf1BankRight,     "uf1_bank_right"      },
    { ButtonId::Uf1ArrowLeft,     "uf1_arrow_left"      },
    { ButtonId::Uf1Btn360,        "uf1_btn_360"         },
    { ButtonId::Uf1ArrowRight,    "uf1_arrow_right"     },
    { ButtonId::Uf1Scrub,         "uf1_scrub"           },
    { ButtonId::Uf1NavUp,         "uf1_nav_up"          },
    { ButtonId::Uf1NavLeft,       "uf1_nav_left"        },
    { ButtonId::Uf1NavCentre,     "uf1_nav_centre"      },
    { ButtonId::Uf1NavRight,      "uf1_nav_right"       },
    { ButtonId::Uf1NavDown,       "uf1_nav_down"        },
    // Per-mode nav cross — 5 keys x 6 modes. Order MUST match the enum block
    // in Bindings.h (mode-minor: Playhead, Scrub, Items, Envelope, Razor, Fades).
    // Without a name a binding does not serialise and the editor collapses,
    // so all of them are listed even though they are never typed by hand.
    { ButtonId::Uf1NavUpPlayhead, "uf1_nav_up_playhead" },
    { ButtonId::Uf1NavUpScrub, "uf1_nav_up_scrub" },
    { ButtonId::Uf1NavUpItems, "uf1_nav_up_items" },
    { ButtonId::Uf1NavUpEnvelope, "uf1_nav_up_envelope" },
    { ButtonId::Uf1NavUpRazor, "uf1_nav_up_razor" },
    { ButtonId::Uf1NavUpFades, "uf1_nav_up_fades" },
    { ButtonId::Uf1NavUpLanes, "uf1_nav_up_lanes" },
    { ButtonId::Uf1NavUpUser1, "uf1_nav_up_user1" },
    { ButtonId::Uf1NavUpUser2, "uf1_nav_up_user2" },
    { ButtonId::Uf1NavUpUser3, "uf1_nav_up_user3" },
    { ButtonId::Uf1NavUpUser4, "uf1_nav_up_user4" },
    { ButtonId::Uf1NavUpUser5, "uf1_nav_up_user5" },
    { ButtonId::Uf1NavUpUser6, "uf1_nav_up_user6" },
    { ButtonId::Uf1NavUpUser7, "uf1_nav_up_user7" },
    { ButtonId::Uf1NavUpUser8, "uf1_nav_up_user8" },
    { ButtonId::Uf1NavLeftPlayhead, "uf1_nav_left_playhead" },
    { ButtonId::Uf1NavLeftScrub, "uf1_nav_left_scrub" },
    { ButtonId::Uf1NavLeftItems, "uf1_nav_left_items" },
    { ButtonId::Uf1NavLeftEnvelope, "uf1_nav_left_envelope" },
    { ButtonId::Uf1NavLeftRazor, "uf1_nav_left_razor" },
    { ButtonId::Uf1NavLeftFades, "uf1_nav_left_fades" },
    { ButtonId::Uf1NavLeftLanes, "uf1_nav_left_lanes" },
    { ButtonId::Uf1NavLeftUser1, "uf1_nav_left_user1" },
    { ButtonId::Uf1NavLeftUser2, "uf1_nav_left_user2" },
    { ButtonId::Uf1NavLeftUser3, "uf1_nav_left_user3" },
    { ButtonId::Uf1NavLeftUser4, "uf1_nav_left_user4" },
    { ButtonId::Uf1NavLeftUser5, "uf1_nav_left_user5" },
    { ButtonId::Uf1NavLeftUser6, "uf1_nav_left_user6" },
    { ButtonId::Uf1NavLeftUser7, "uf1_nav_left_user7" },
    { ButtonId::Uf1NavLeftUser8, "uf1_nav_left_user8" },
    { ButtonId::Uf1NavCentrePlayhead, "uf1_nav_centre_playhead" },
    { ButtonId::Uf1NavCentreScrub, "uf1_nav_centre_scrub" },
    { ButtonId::Uf1NavCentreItems, "uf1_nav_centre_items" },
    { ButtonId::Uf1NavCentreEnvelope, "uf1_nav_centre_envelope" },
    { ButtonId::Uf1NavCentreRazor, "uf1_nav_centre_razor" },
    { ButtonId::Uf1NavCentreFades, "uf1_nav_centre_fades" },
    { ButtonId::Uf1NavCentreLanes, "uf1_nav_centre_lanes" },
    { ButtonId::Uf1NavCentreUser1, "uf1_nav_centre_user1" },
    { ButtonId::Uf1NavCentreUser2, "uf1_nav_centre_user2" },
    { ButtonId::Uf1NavCentreUser3, "uf1_nav_centre_user3" },
    { ButtonId::Uf1NavCentreUser4, "uf1_nav_centre_user4" },
    { ButtonId::Uf1NavCentreUser5, "uf1_nav_centre_user5" },
    { ButtonId::Uf1NavCentreUser6, "uf1_nav_centre_user6" },
    { ButtonId::Uf1NavCentreUser7, "uf1_nav_centre_user7" },
    { ButtonId::Uf1NavCentreUser8, "uf1_nav_centre_user8" },
    { ButtonId::Uf1NavRightPlayhead, "uf1_nav_right_playhead" },
    { ButtonId::Uf1NavRightScrub, "uf1_nav_right_scrub" },
    { ButtonId::Uf1NavRightItems, "uf1_nav_right_items" },
    { ButtonId::Uf1NavRightEnvelope, "uf1_nav_right_envelope" },
    { ButtonId::Uf1NavRightRazor, "uf1_nav_right_razor" },
    { ButtonId::Uf1NavRightFades, "uf1_nav_right_fades" },
    { ButtonId::Uf1NavRightLanes, "uf1_nav_right_lanes" },
    { ButtonId::Uf1NavRightUser1, "uf1_nav_right_user1" },
    { ButtonId::Uf1NavRightUser2, "uf1_nav_right_user2" },
    { ButtonId::Uf1NavRightUser3, "uf1_nav_right_user3" },
    { ButtonId::Uf1NavRightUser4, "uf1_nav_right_user4" },
    { ButtonId::Uf1NavRightUser5, "uf1_nav_right_user5" },
    { ButtonId::Uf1NavRightUser6, "uf1_nav_right_user6" },
    { ButtonId::Uf1NavRightUser7, "uf1_nav_right_user7" },
    { ButtonId::Uf1NavRightUser8, "uf1_nav_right_user8" },
    { ButtonId::Uf1NavDownPlayhead, "uf1_nav_down_playhead" },
    { ButtonId::Uf1NavDownScrub, "uf1_nav_down_scrub" },
    { ButtonId::Uf1NavDownItems, "uf1_nav_down_items" },
    { ButtonId::Uf1NavDownEnvelope, "uf1_nav_down_envelope" },
    { ButtonId::Uf1NavDownRazor, "uf1_nav_down_razor" },
    { ButtonId::Uf1NavDownFades, "uf1_nav_down_fades" },
    { ButtonId::Uf1NavDownLanes, "uf1_nav_down_lanes" },
    { ButtonId::Uf1NavDownUser1, "uf1_nav_down_user1" },
    { ButtonId::Uf1NavDownUser2, "uf1_nav_down_user2" },
    { ButtonId::Uf1NavDownUser3, "uf1_nav_down_user3" },
    { ButtonId::Uf1NavDownUser4, "uf1_nav_down_user4" },
    { ButtonId::Uf1NavDownUser5, "uf1_nav_down_user5" },
    { ButtonId::Uf1NavDownUser6, "uf1_nav_down_user6" },
    { ButtonId::Uf1NavDownUser7, "uf1_nav_down_user7" },
    { ButtonId::Uf1NavDownUser8, "uf1_nav_down_user8" },
    { ButtonId::Uf1SecLeft,       "uf1_sec_left"        },
    { ButtonId::Uf1SecRight,      "uf1_sec_right"       },
    { ButtonId::Uf1Cycle,         "uf1_cycle"           },
    { ButtonId::Uf1Click,         "uf1_click"           },
    { ButtonId::Uf1SecKey1,       "uf1_sec_key_1"       },
    { ButtonId::Uf1SecKey2,       "uf1_sec_key_2"       },
    { ButtonId::Uf1Shift,         "uf1_shift"           },
    { ButtonId::Uf1Flip,          "uf1_flip"            },
    { ButtonId::Uf1Master,        "uf1_master"          },
    { ButtonId::Uf1Rwd,           "uf1_rwd"             },
    { ButtonId::Uf1Ffw,           "uf1_ffw"             },
    { ButtonId::Uf1Stop,          "uf1_stop"            },
    { ButtonId::Uf1Play,          "uf1_play"            },
    { ButtonId::Uf1Rec,           "uf1_rec"             },
    { ButtonId::Uf1ChannelEncoder,"uf1_channel_encoder" },
    { ButtonId::Uf1FiveToEightPlugin,      "uf1_5_to_8_plugin" },
    { ButtonId::Uf1FiveToEightDaw,         "uf1_5_to_8_daw" },
    { ButtonId::Uf1FiveToEightMeter,       "uf1_5_to_8_meter" },
    { ButtonId::Uf1FiveToEightSends,       "uf1_5_to_8_sends" },
    { ButtonId::Uf1ArrowLeftPlugin,        "uf1_arrow_left_plugin" },
    { ButtonId::Uf1ArrowLeftDaw,           "uf1_arrow_left_daw" },
    { ButtonId::Uf1ArrowLeftMeter,         "uf1_arrow_left_meter" },
    { ButtonId::Uf1ArrowLeftSends,         "uf1_arrow_left_sends" },
    { ButtonId::Uf1ArrowRightPlugin,       "uf1_arrow_right_plugin" },
    { ButtonId::Uf1ArrowRightDaw,          "uf1_arrow_right_daw" },
    { ButtonId::Uf1ArrowRightMeter,        "uf1_arrow_right_meter" },
    { ButtonId::Uf1ArrowRightSends,        "uf1_arrow_right_sends" },
    { ButtonId::Uf1ChannelSoftKeyPlugin,   "uf1_channel_soft_plugin" },
    { ButtonId::Uf1ChannelSoftKeyDaw,      "uf1_channel_soft_daw" },
    { ButtonId::Uf1ChannelSoftKeyMeter,    "uf1_channel_soft_meter" },
    { ButtonId::Uf1ChannelSoftKeySends,    "uf1_channel_soft_sends" },
    { ButtonId::Uf1Foot1,         "uf1_foot_1"          },
    { ButtonId::Uf1Foot2,         "uf1_foot_2"          },
    { ButtonId::Uf1JogUser1Left, "uf1_jog_user1_left" },
    { ButtonId::Uf1JogUser1Right, "uf1_jog_user1_right" },
    { ButtonId::Uf1JogUser2Left, "uf1_jog_user2_left" },
    { ButtonId::Uf1JogUser2Right, "uf1_jog_user2_right" },
    { ButtonId::Uf1JogUser3Left, "uf1_jog_user3_left" },
    { ButtonId::Uf1JogUser3Right, "uf1_jog_user3_right" },
    { ButtonId::Uf1JogUser4Left, "uf1_jog_user4_left" },
    { ButtonId::Uf1JogUser4Right, "uf1_jog_user4_right" },
    { ButtonId::Uf1JogUser5Left, "uf1_jog_user5_left" },
    { ButtonId::Uf1JogUser5Right, "uf1_jog_user5_right" },
    { ButtonId::Uf1JogUser6Left, "uf1_jog_user6_left" },
    { ButtonId::Uf1JogUser6Right, "uf1_jog_user6_right" },
    { ButtonId::Uf1JogUser7Left, "uf1_jog_user7_left" },
    { ButtonId::Uf1JogUser7Right, "uf1_jog_user7_right" },
    { ButtonId::Uf1JogUser8Left, "uf1_jog_user8_left" },
    { ButtonId::Uf1JogUser8Right, "uf1_jog_user8_right" },
    { ButtonId::Uf1Jog,           "uf1_jog"             },
    { ButtonId::Uf8EncZoomUpChSelect, "uf8_enc_zoom_up_ch_select" },
    { ButtonId::Uf8EncZoomUpNudge, "uf8_enc_zoom_up_nudge" },
    { ButtonId::Uf8EncZoomUpMousewheel, "uf8_enc_zoom_up_mousewheel" },
    { ButtonId::Uf8EncZoomUpInstance, "uf8_enc_zoom_up_instance" },
    { ButtonId::Uf8EncZoomUpFxCycle, "uf8_enc_zoom_up_fx_cycle" },
    { ButtonId::Uf8EncZoomUpSelsetCycle, "uf8_enc_zoom_up_selset_cycle" },
    { ButtonId::Uf8EncZoomUpMarkers, "uf8_enc_zoom_up_markers" },
    { ButtonId::Uf8EncZoomUpBankBy1, "uf8_enc_zoom_up_bank_by_1" },
    { ButtonId::Uf8EncZoomUpLastParam, "uf8_enc_zoom_up_last_param" },
    { ButtonId::Uf8EncZoomUpFxScrollAll, "uf8_enc_zoom_up_fx_scroll_all" },
    { ButtonId::Uf8EncZoomUpInstanceScrollAll, "uf8_enc_zoom_up_instance_scroll_all" },
    { ButtonId::Uf8EncZoomUpFxMove, "uf8_enc_zoom_up_fx_move" },
    { ButtonId::Uf8EncZoomUpCsCycle, "uf8_enc_zoom_up_cs_cycle" },
    { ButtonId::Uf8EncZoomUpBcCycle, "uf8_enc_zoom_up_bc_cycle" },
    { ButtonId::Uf8EncZoomUpFavCycle, "uf8_enc_zoom_up_fav_cycle" },
    { ButtonId::Uf8EncZoomUpLanes, "uf8_enc_zoom_up_lanes" },
    { ButtonId::Uf8EncZoomDownChSelect, "uf8_enc_zoom_down_ch_select" },
    { ButtonId::Uf8EncZoomDownNudge, "uf8_enc_zoom_down_nudge" },
    { ButtonId::Uf8EncZoomDownMousewheel, "uf8_enc_zoom_down_mousewheel" },
    { ButtonId::Uf8EncZoomDownInstance, "uf8_enc_zoom_down_instance" },
    { ButtonId::Uf8EncZoomDownFxCycle, "uf8_enc_zoom_down_fx_cycle" },
    { ButtonId::Uf8EncZoomDownSelsetCycle, "uf8_enc_zoom_down_selset_cycle" },
    { ButtonId::Uf8EncZoomDownMarkers, "uf8_enc_zoom_down_markers" },
    { ButtonId::Uf8EncZoomDownBankBy1, "uf8_enc_zoom_down_bank_by_1" },
    { ButtonId::Uf8EncZoomDownLastParam, "uf8_enc_zoom_down_last_param" },
    { ButtonId::Uf8EncZoomDownFxScrollAll, "uf8_enc_zoom_down_fx_scroll_all" },
    { ButtonId::Uf8EncZoomDownInstanceScrollAll, "uf8_enc_zoom_down_instance_scroll_all" },
    { ButtonId::Uf8EncZoomDownFxMove, "uf8_enc_zoom_down_fx_move" },
    { ButtonId::Uf8EncZoomDownCsCycle, "uf8_enc_zoom_down_cs_cycle" },
    { ButtonId::Uf8EncZoomDownBcCycle, "uf8_enc_zoom_down_bc_cycle" },
    { ButtonId::Uf8EncZoomDownFavCycle, "uf8_enc_zoom_down_fav_cycle" },
    { ButtonId::Uf8EncZoomDownLanes, "uf8_enc_zoom_down_lanes" },
    { ButtonId::Uf8EncZoomLeftChSelect, "uf8_enc_zoom_left_ch_select" },
    { ButtonId::Uf8EncZoomLeftNudge, "uf8_enc_zoom_left_nudge" },
    { ButtonId::Uf8EncZoomLeftMousewheel, "uf8_enc_zoom_left_mousewheel" },
    { ButtonId::Uf8EncZoomLeftInstance, "uf8_enc_zoom_left_instance" },
    { ButtonId::Uf8EncZoomLeftFxCycle, "uf8_enc_zoom_left_fx_cycle" },
    { ButtonId::Uf8EncZoomLeftSelsetCycle, "uf8_enc_zoom_left_selset_cycle" },
    { ButtonId::Uf8EncZoomLeftMarkers, "uf8_enc_zoom_left_markers" },
    { ButtonId::Uf8EncZoomLeftBankBy1, "uf8_enc_zoom_left_bank_by_1" },
    { ButtonId::Uf8EncZoomLeftLastParam, "uf8_enc_zoom_left_last_param" },
    { ButtonId::Uf8EncZoomLeftFxScrollAll, "uf8_enc_zoom_left_fx_scroll_all" },
    { ButtonId::Uf8EncZoomLeftInstanceScrollAll, "uf8_enc_zoom_left_instance_scroll_all" },
    { ButtonId::Uf8EncZoomLeftFxMove, "uf8_enc_zoom_left_fx_move" },
    { ButtonId::Uf8EncZoomLeftCsCycle, "uf8_enc_zoom_left_cs_cycle" },
    { ButtonId::Uf8EncZoomLeftBcCycle, "uf8_enc_zoom_left_bc_cycle" },
    { ButtonId::Uf8EncZoomLeftFavCycle, "uf8_enc_zoom_left_fav_cycle" },
    { ButtonId::Uf8EncZoomLeftLanes, "uf8_enc_zoom_left_lanes" },
    { ButtonId::Uf8EncZoomRightChSelect, "uf8_enc_zoom_right_ch_select" },
    { ButtonId::Uf8EncZoomRightNudge, "uf8_enc_zoom_right_nudge" },
    { ButtonId::Uf8EncZoomRightMousewheel, "uf8_enc_zoom_right_mousewheel" },
    { ButtonId::Uf8EncZoomRightInstance, "uf8_enc_zoom_right_instance" },
    { ButtonId::Uf8EncZoomRightFxCycle, "uf8_enc_zoom_right_fx_cycle" },
    { ButtonId::Uf8EncZoomRightSelsetCycle, "uf8_enc_zoom_right_selset_cycle" },
    { ButtonId::Uf8EncZoomRightMarkers, "uf8_enc_zoom_right_markers" },
    { ButtonId::Uf8EncZoomRightBankBy1, "uf8_enc_zoom_right_bank_by_1" },
    { ButtonId::Uf8EncZoomRightLastParam, "uf8_enc_zoom_right_last_param" },
    { ButtonId::Uf8EncZoomRightFxScrollAll, "uf8_enc_zoom_right_fx_scroll_all" },
    { ButtonId::Uf8EncZoomRightInstanceScrollAll, "uf8_enc_zoom_right_instance_scroll_all" },
    { ButtonId::Uf8EncZoomRightFxMove, "uf8_enc_zoom_right_fx_move" },
    { ButtonId::Uf8EncZoomRightCsCycle, "uf8_enc_zoom_right_cs_cycle" },
    { ButtonId::Uf8EncZoomRightBcCycle, "uf8_enc_zoom_right_bc_cycle" },
    { ButtonId::Uf8EncZoomRightFavCycle, "uf8_enc_zoom_right_fav_cycle" },
    { ButtonId::Uf8EncZoomRightLanes, "uf8_enc_zoom_right_lanes" },
    { ButtonId::Uf8EncZoomCenterChSelect, "uf8_enc_zoom_center_ch_select" },
    { ButtonId::Uf8EncZoomCenterNudge, "uf8_enc_zoom_center_nudge" },
    { ButtonId::Uf8EncZoomCenterMousewheel, "uf8_enc_zoom_center_mousewheel" },
    { ButtonId::Uf8EncZoomCenterInstance, "uf8_enc_zoom_center_instance" },
    { ButtonId::Uf8EncZoomCenterFxCycle, "uf8_enc_zoom_center_fx_cycle" },
    { ButtonId::Uf8EncZoomCenterSelsetCycle, "uf8_enc_zoom_center_selset_cycle" },
    { ButtonId::Uf8EncZoomCenterMarkers, "uf8_enc_zoom_center_markers" },
    { ButtonId::Uf8EncZoomCenterBankBy1, "uf8_enc_zoom_center_bank_by_1" },
    { ButtonId::Uf8EncZoomCenterLastParam, "uf8_enc_zoom_center_last_param" },
    { ButtonId::Uf8EncZoomCenterFxScrollAll, "uf8_enc_zoom_center_fx_scroll_all" },
    { ButtonId::Uf8EncZoomCenterInstanceScrollAll, "uf8_enc_zoom_center_instance_scroll_all" },
    { ButtonId::Uf8EncZoomCenterFxMove, "uf8_enc_zoom_center_fx_move" },
    { ButtonId::Uf8EncZoomCenterCsCycle, "uf8_enc_zoom_center_cs_cycle" },
    { ButtonId::Uf8EncZoomCenterBcCycle, "uf8_enc_zoom_center_bc_cycle" },
    { ButtonId::Uf8EncZoomCenterFavCycle, "uf8_enc_zoom_center_fav_cycle" },
    { ButtonId::Uf8EncZoomCenterLanes, "uf8_enc_zoom_center_lanes" },
    { ButtonId::Uf8EncChannelPushChSelect, "uf8_enc_channel_push_ch_select" },
    { ButtonId::Uf8EncChannelPushNudge, "uf8_enc_channel_push_nudge" },
    { ButtonId::Uf8EncChannelPushMousewheel, "uf8_enc_channel_push_mousewheel" },
    { ButtonId::Uf8EncChannelPushInstance, "uf8_enc_channel_push_instance" },
    { ButtonId::Uf8EncChannelPushFxCycle, "uf8_enc_channel_push_fx_cycle" },
    { ButtonId::Uf8EncChannelPushSelsetCycle, "uf8_enc_channel_push_selset_cycle" },
    { ButtonId::Uf8EncChannelPushMarkers, "uf8_enc_channel_push_markers" },
    { ButtonId::Uf8EncChannelPushBankBy1, "uf8_enc_channel_push_bank_by_1" },
    { ButtonId::Uf8EncChannelPushLastParam, "uf8_enc_channel_push_last_param" },
    { ButtonId::Uf8EncChannelPushFxScrollAll, "uf8_enc_channel_push_fx_scroll_all" },
    { ButtonId::Uf8EncChannelPushInstanceScrollAll, "uf8_enc_channel_push_instance_scroll_all" },
    { ButtonId::Uf8EncChannelPushFxMove, "uf8_enc_channel_push_fx_move" },
    { ButtonId::Uf8EncChannelPushCsCycle, "uf8_enc_channel_push_cs_cycle" },
    { ButtonId::Uf8EncChannelPushBcCycle, "uf8_enc_channel_push_bc_cycle" },
    { ButtonId::Uf8EncChannelPushFavCycle, "uf8_enc_channel_push_fav_cycle" },
    { ButtonId::Uf8EncChannelPushLanes, "uf8_enc_channel_push_lanes" },
};

} // namespace

bool splitPerEncModeUf8Id(ButtonId id, ButtonId* baseOut, int* modeOut)
{
    static const ButtonId kBase[] = {
        ButtonId::ZoomUp, ButtonId::ZoomDown, ButtonId::ZoomLeft,
        ButtonId::ZoomRight, ButtonId::ZoomCenter, ButtonId::ChannelPush,
    };
    const int first = static_cast<int>(ButtonId::Uf8EncZoomUpChSelect);
    const int v = static_cast<int>(id) - first;
    if (v < 0 || v >= 6 * kUf8EncModeCountForKeys) return false;
    if (baseOut) *baseOut = kBase[v / kUf8EncModeCountForKeys];
    if (modeOut) *modeOut = v % kUf8EncModeCountForKeys;
    return true;
}

bool splitPerViewUf1Id(ButtonId id, ButtonId* baseOut, int* viewOut)
{
    struct Grp { ButtonId first; ButtonId base; };
    static const Grp kGrp[] = {
        { ButtonId::Uf1FiveToEightPlugin,    ButtonId::Uf1FiveToEight    },
        { ButtonId::Uf1ArrowLeftPlugin,      ButtonId::Uf1ArrowLeft      },
        { ButtonId::Uf1ArrowRightPlugin,     ButtonId::Uf1ArrowRight     },
        { ButtonId::Uf1ChannelSoftKeyPlugin, ButtonId::Uf1ChannelSoftKey },
    };
    for (const auto& g : kGrp) {
        const int lo = static_cast<int>(g.first);
        const int v  = static_cast<int>(id);
        if (v >= lo && v < lo + kUf1ViewCountForKeys) {
            if (baseOut) *baseOut = g.base;
            if (viewOut) *viewOut = v - lo;
            return true;
        }
    }
    return false;
}

bool splitPerModeNavId(ButtonId id, ButtonId* baseOut, int* modeOut)
{
    struct Grp { ButtonId first; ButtonId base; };
    static const Grp kGrp[] = {
        { ButtonId::Uf1NavUpPlayhead,     ButtonId::Uf1NavUp     },
        { ButtonId::Uf1NavLeftPlayhead,   ButtonId::Uf1NavLeft   },
        { ButtonId::Uf1NavCentrePlayhead, ButtonId::Uf1NavCentre },
        { ButtonId::Uf1NavRightPlayhead,  ButtonId::Uf1NavRight  },
        { ButtonId::Uf1NavDownPlayhead,   ButtonId::Uf1NavDown   },
    };
    for (const auto& g : kGrp) {
        const int lo = static_cast<int>(g.first);
        const int v  = static_cast<int>(id);
        if (v >= lo && v < lo + kUf1JogModeCountForNav) {
            if (baseOut) *baseOut = g.base;
            if (modeOut) *modeOut = v - lo;
            return true;
        }
    }
    return false;
}

const char* toName(ButtonId id)
{
    for (auto& e : kNames) if (e.id == id) return e.name;
    return "";
}

ButtonId fromName(const char* name)
{
    if (!name) return ButtonId::None;
    for (auto& e : kNames) if (std::strcmp(e.name, name) == 0) return e.id;
    return ButtonId::None;
}

ButtonId fromUf8DeviceId(uint8_t id)
{
    switch (id) {
        case 0x00: return ButtonId::Foot1;
        case 0x01: return ButtonId::Foot2;
        case 0x6F: return ButtonId::Fine;
        case 0x73: return ButtonId::Nav;
        case 0x74: return ButtonId::Nudge;
        case 0x75: return ButtonId::EncFocus;
        case 0x76: return ButtonId::ChannelPush;
        case 0x58: return ButtonId::AutoOff;
        case 0x59: return ButtonId::AutoRead;
        case 0x5A: return ButtonId::AutoWrite;
        case 0x5B: return ButtonId::AutoTrim;
        case 0x5C: return ButtonId::AutoLatch;
        case 0x5D: return ButtonId::AutoTouch;
        case 0x7A: return ButtonId::ZoomUp;
        case 0x7E: return ButtonId::ZoomDown;
        case 0x7B: return ButtonId::ZoomLeft;
        case 0x7D: return ButtonId::ZoomRight;
        case 0x7C: return ButtonId::ZoomCenter;
        case 0x54: return ButtonId::Flip;
        case 0x50: return ButtonId::PluginBtn;
        case 0x46: return ButtonId::Btn360;
        case 0x6E: return ButtonId::Pan;
        case 0x43: return ButtonId::Quick1;
        case 0x44: return ButtonId::Quick2;
        case 0x45: return ButtonId::Quick3;
        case 0x52: return ButtonId::PageLeft;
        case 0x53: return ButtonId::PageRight;
        case 0x78: return ButtonId::BankLeft;
        case 0x79: return ButtonId::BankRight;
        case 0x40: return ButtonId::Layer1;
        case 0x41: return ButtonId::Layer2;
        case 0x42: return ButtonId::Layer3;
        // Send/Plugin row 0x48..0x4F (docs/buttons-leds-quickref.md).
        case 0x48: return ButtonId::SendPlugin1;
        case 0x49: return ButtonId::SendPlugin2;
        case 0x4A: return ButtonId::SendPlugin3;
        case 0x4B: return ButtonId::SendPlugin4;
        case 0x4C: return ButtonId::SendPlugin5;
        case 0x4D: return ButtonId::SendPlugin6;
        case 0x4E: return ButtonId::SendPlugin7;
        case 0x4F: return ButtonId::SendPlugin8;
        case 0x51: return ButtonId::Channel;
        // Top-soft-keys 0x18..0x1F (one per strip, above the V-Pots).
        case 0x18: return ButtonId::TopSoftKey1;
        case 0x19: return ButtonId::TopSoftKey2;
        case 0x1A: return ButtonId::TopSoftKey3;
        case 0x1B: return ButtonId::TopSoftKey4;
        case 0x1C: return ButtonId::TopSoftKey5;
        case 0x1D: return ButtonId::TopSoftKey6;
        case 0x1E: return ButtonId::TopSoftKey7;
        case 0x1F: return ButtonId::TopSoftKey8;
        // SSL plug-in soft-key bank selectors 0x68..0x6D.
        case 0x68: return ButtonId::VPotBank;
        case 0x69: return ButtonId::SoftKey1Bank;
        case 0x6A: return ButtonId::SoftKey2Bank;
        case 0x6B: return ButtonId::SoftKey3Bank;
        case 0x6C: return ButtonId::SoftKey4Bank;
        case 0x6D: return ButtonId::SoftKey5Bank;
        // Selection-mode row 0x70/0x71/0x72 (Norm/CLEAR, Rec/ALL, Auto/ZERO).
        case 0x70: return ButtonId::SelectionNorm;
        case 0x71: return ButtonId::SelectionRec;
        case 0x72: return ButtonId::SelectionAuto;
        default:   return ButtonId::None;
    }
}

ButtonId fromUf1DeviceId(uint8_t id)
{
    switch (id) {
        // Footswitch jacks — the UF8's ids, and the UF1 really does use them
        // (tapped at the device 2026-09-03). Same FF 22 button frame.
        case 0x00: return ButtonId::Uf1Foot1;
        case 0x01: return ButtonId::Uf1Foot2;
        // V-Pot + channel-encoder pushes 0x08..0x0D.
        case 0x08: return ButtonId::Uf1VpotAbovePush;
        case 0x09: return ButtonId::Uf1Vpot1Push;
        case 0x0A: return ButtonId::Uf1Vpot2Push;
        case 0x0B: return ButtonId::Uf1Vpot3Push;
        case 0x0C: return ButtonId::Uf1Vpot4Push;
        case 0x0D: return ButtonId::Uf1ChannelPush;
        // Soft keys 0x18..0x1C.
        case 0x18: return ButtonId::Uf1ChannelSoftKey;
        case 0x19: return ButtonId::Uf1DisplaySoft1;
        case 0x1A: return ButtonId::Uf1DisplaySoft2;
        case 0x1B: return ButtonId::Uf1DisplaySoft3;
        case 0x1C: return ButtonId::Uf1DisplaySoft4;
        // Channel strip 0x1D..0x1F.
        case 0x1D: return ButtonId::Uf1Solo;
        case 0x1E: return ButtonId::Uf1Cut;
        case 0x1F: return ButtonId::Uf1Sel;
        // Nav block 0x21..0x27 (0x20 MODE handled locally, returns None).
        case 0x21: return ButtonId::Uf1BankLeft;
        case 0x22: return ButtonId::Uf1FiveToEight;
        case 0x23: return ButtonId::Uf1BankRight;
        case 0x24: return ButtonId::Uf1ArrowLeft;
        case 0x25: return ButtonId::Uf1Btn360;
        case 0x26: return ButtonId::Uf1ArrowRight;
        case 0x27: return ButtonId::Uf1Scrub;
        // NAV cross 0x28..0x2C.
        case 0x28: return ButtonId::Uf1NavUp;
        case 0x29: return ButtonId::Uf1NavLeft;
        case 0x2A: return ButtonId::Uf1NavCentre;
        case 0x2B: return ButtonId::Uf1NavRight;
        case 0x2C: return ButtonId::Uf1NavDown;
        // Secondary transport 0x30..0x36.
        case 0x30: return ButtonId::Uf1SecLeft;
        case 0x31: return ButtonId::Uf1SecRight;
        case 0x32: return ButtonId::Uf1Cycle;
        case 0x33: return ButtonId::Uf1Click;
        case 0x34: return ButtonId::Uf1SecKey1;
        case 0x35: return ButtonId::Uf1SecKey2;
        case 0x36: return ButtonId::Uf1Shift;
        // Flip / Master / primary transport 0x38..0x3E.
        case 0x38: return ButtonId::Uf1Flip;
        case 0x39: return ButtonId::Uf1Master;
        case 0x3A: return ButtonId::Uf1Rwd;
        case 0x3B: return ButtonId::Uf1Ffw;
        case 0x3C: return ButtonId::Uf1Stop;
        case 0x3D: return ButtonId::Uf1Play;
        case 0x3E: return ButtonId::Uf1Rec;
        default:   return ButtonId::None;
    }
}

namespace {

// ---- Behavior / ActionType <-> string -------------------------------------

const char* behaviorName(Behavior b)
{
    switch (b) {
        case Behavior::Momentary: return "momentary";
        case Behavior::Toggle:    return "toggle";
        case Behavior::Hold:      return "hold";
    }
    return "momentary";
}

Behavior behaviorFromName(const char* s)
{
    if (!s) return Behavior::Momentary;
    if (std::strcmp(s, "toggle") == 0) return Behavior::Toggle;
    if (std::strcmp(s, "hold")   == 0) return Behavior::Hold;
    return Behavior::Momentary;
}

const char* actionTypeName(ActionType t)
{
    switch (t) {
        case ActionType::Noop:     return "noop";
        case ActionType::Reaper:   return "reaper";
        case ActionType::Keyboard: return "keyboard";
        case ActionType::Builtin:  return "builtin";
        case ActionType::Midi:     return "midi";
    }
    return "noop";
}

ActionType actionTypeFromName(const char* s)
{
    if (!s) return ActionType::Noop;
    if (std::strcmp(s, "reaper")   == 0) return ActionType::Reaper;
    if (std::strcmp(s, "keyboard") == 0) return ActionType::Keyboard;
    if (std::strcmp(s, "builtin")  == 0) return ActionType::Builtin;
    if (std::strcmp(s, "midi")     == 0) return ActionType::Midi;
    return ActionType::Noop;
}

const char* brightnessName(Brightness b)
{
    switch (b) {
        case Brightness::Off:    return "off";
        case Brightness::Dim:    return "dim";
        case Brightness::Bright: return "bright";
    }
    return "bright";
}

Brightness brightnessFromName(const char* s)
{
    if (!s) return Brightness::Bright;
    if (std::strcmp(s, "off") == 0) return Brightness::Off;
    if (std::strcmp(s, "dim") == 0) return Brightness::Dim;
    return Brightness::Bright;
}

// ---- Module state ---------------------------------------------------------

std::mutex                                 g_cfgMutex;
Config                                     g_cfg;
std::unordered_map<std::string, BuiltinDescriptor> g_builtins;

// ⇨ THE RME SIDE-CAR'S BANKS BELONG TO ANOTHER FILE (25.09.2026, Frank: the
// whole side-car configuration comes from ORC). Set by a host that reads them
// from there (setSideCarSource): this host then never WRITES banks
// kUf1RmeBankBase.. to its own file, and the next save takes them out of it.
// ORC never sets it and keeps writing its orc.json as before.
std::atomic<bool> g_sideCarBanksForeign{false};
bool serializesUf1Bank_(int b)
{
    if (!g_sideCarBanksForeign.load()) return true;
    return b < kUf1RmeBankBase || b >= kUf1RmeBankBase + kUf1RmeBankCount;
}

// Mixer auto-switch save slot. -1 means "no transient swap in effect".
// When the mixer opens and a Layer 2/3 has auto_when_mixer_visible=true,
// we stash the currently-active layer here and flip activeLayer to the
// flagged one. On mixer close (or a manual layer press in the meantime)
// we restore (or invalidate) this slot.
int g_savedLayer = -1;

// Long-press support — measured from press-edge per (layer, button-id).
// Threshold is 500 ms (matches generic "tap vs hold" UX expectations).
constexpr std::chrono::milliseconds kLongPressThreshold{500};

// dispatch() runs on the INPUT threads (UF8 / UC1 / UF1 — three distinct
// threads), and tickLongPressThreshold() polls these same two maps from
// the MAIN thread (onTimer). So every access to g_pressStart /
// g_longPressStart MUST hold g_pressMx. The old "needs no locking"
// comment predated the main-thread threshold poll and is no longer true.
// Never call runSlot_ while holding this lock — a fired builtin can
// re-enter dispatch on the same thread; collect under the lock, fire
// after unlocking.
std::mutex g_pressMx;

// Per-press record so the long-press path knows both WHEN the press
// started AND WHICH modifier was held at press time. Snapshot stays
// stable across the press window even if the user releases the
// modifier mid-hold — gives predictable Shift+button semantics.
//
// The long-press now fires WHILE HELD at the 0.5 s threshold (via
// tickLongPressThreshold), not on the release edge — the UF1 sometimes
// drops/reorders the button-release event, so a release-edge fire could
// be lost. When a press arms a long-press, longArmed is set and longSlot
// holds a COPY of the resolved long slot so the timer can fire it with no
// binding lookup. longFired flips true the moment the timer fires it, so
// the release edge cleans up without re-firing (short OR long).
// ⇨ RAPID FIRE haengt an denselben zwei Karten: hat der Slot `repeat`, setzt der
// Tick nach jedem Schuss `nextFire` statt zu sperren, und `longFired` bleibt
// gesetzt, damit das Loslassen weiterhin den kurzen Druck unterdrueckt.
struct PressRecord {
    std::chrono::steady_clock::time_point start;
    std::chrono::steady_clock::time_point nextFire;
    Modifier                              mod       = Modifier::Plain;
    bool                                  longArmed = false;
    bool                                  longFired = false;
    bool                                  longCancelled = false;  // cancelLongPress
    ActionSlot                            longSlot;
    ButtonId                              id        = ButtonId::None;
};
std::unordered_map<uint32_t, PressRecord> g_pressStart;

// ---- Wake swallow (see armWakeSwallow in Bindings.h) -----------------------
// The window only has to outlive the microseconds between the surface waking
// and this button's own dispatch call, and stay well under a deliberate second
// press. Both maps below are guarded by g_pressMx like the press maps.
constexpr int64_t kWakeSwallowMs = 250;
std::atomic<int64_t> g_wakeSwallowUntilMs{0};
std::unordered_set<int> g_wakeSwallowed;      // raw ButtonId of swallowed presses

int64_t steadyNowMs_()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// True when this event belongs to the wake and must not reach a binding.
bool wakeSwallow_(ButtonId id, bool pressed)
{
    const int key = static_cast<int>(id);
    std::lock_guard<std::mutex> lk(g_pressMx);
    if (pressed) {
        if (steadyNowMs_() >= g_wakeSwallowUntilMs.load()) {
            // ⚠ A press outside the window also clears any stale latch for this
            // button. The UF1 is known to drop button releases (see the
            // release-edge guard in dispatch), so without this a lost release
            // would arm the swallow forever and eat the NEXT real release,
            // leaving a Momentary binding stuck on.
            g_wakeSwallowed.erase(key);
            return false;
        }
        g_wakeSwallowed.insert(key);
        return true;
    }
    return g_wakeSwallowed.erase(key) > 0;
}

// Separate tracker for Toggle / Hold + long-press. The Momentary path
// reuses g_pressStart (deferred-primary semantics); Toggle and Hold need
// their own map because the standard path consumes g_pressStart for Hold
// before we can read the held duration. Keys are pressKey(layer, id).
std::unordered_map<uint32_t, PressRecord> g_longPressStart;

// Double-press support. A 2nd press of the same (layer, button) within
// kDoubleClickMs of the previous PRESS fires the binding's doublePress
// slot ADDITIVELY (the single press already fired normally). Mirrors the
// SHIFT double-click window (kShiftDoubleClickMs, registerModifierBuiltins).
// Guarded by g_pressMx like the other press maps. The map holds the last
// press timestamp; it's reset the moment a double fires so a triple-tap
// doesn't fire the double twice on the 3rd press.
constexpr std::chrono::milliseconds kDoubleClickMs{400};
std::unordered_map<uint32_t, std::chrono::steady_clock::time_point>
    g_lastPressAt;

// Modifier state, set by main.cpp's mod_shift / mod_cmd / mod_ctrl
// builtin handlers. dispatch reads currentModifierSnapshot() at press
// edge; precedence at snapshot time is Ctrl > Cmd > Shift > Plain so
// the most specific bind wins when multiple modifiers are held.
std::atomic<bool> g_modShiftHeld{false};
std::atomic<bool> g_modCmdHeld  {false};
std::atomic<bool> g_modCtrlHeld {false};
// Keyboard-modifier mirrors — fed from main.cpp's onTimer host-OS poll
// (CGEventSourceFlagsState on macOS, GetAsyncKeyState on Windows,
// no-op on Linux). OR'd with the matching HW flag at the read sites
// below, so a `mod_*` HW binding AND the keyboard key can each
// independently engage the corresponding slot. Cmd has no Windows
// keyboard source (the Windows key is OS-reserved and not claimed).
// Frank 2026-05-22.
std::atomic<bool> g_modShiftKbHeld{false};
std::atomic<bool> g_modCmdKbHeld  {false};
std::atomic<bool> g_modCtrlKbHeld {false};

// Monotonic counter bumped on every mutation of g_cfg (setBinding,
// clearBinding, layer setters, load, importFrom). main.cpp reads this
// in pushUf8GlobalLeds and invalidates its dedup cache on a delta so
// LED-colour edits in Settings → Bindings reach the hardware on the
// next tick instead of waiting for a press to dirty the state.
std::atomic<uint64_t> g_bindingsGen{0};

// Per-ButtonId modifier of the last action that ACTUALLY fired (slot
// type != Noop). Lets the LED pusher resolve the active-state colour
// from the slot whose action is engaged — Shift+press of a Toggle
// button now keeps the LED showing the Shift slot's active colour
// after release, instead of falling back to Plain. Sized to 256 to
// cover any future ButtonId additions without resizing.
constexpr size_t kLastFiredModSize = 512;   // > every ButtonId (Uf1Jog + the UF8 per-encoder-mode block)
// MSVC can't instantiate std::array<std::atomic<T>, N> (deleted copy
// ctor on std::atomic propagates through std::array's aggregate init);
// the raw C array works on all compilers.
std::atomic<uint8_t> g_lastFiredMod[kLastFiredModSize] = {};
static_assert(static_cast<int>(ButtonId::Uf8EncChannelPushLanes)
              == static_cast<int>(ButtonId::Uf8EncZoomUpChSelect) + 6 * kUf8EncModeCountForKeys - 1,
              "the per-encoder-mode block must stay six contiguous groups of kUf8EncModeCountForKeys");
static_assert(static_cast<size_t>(ButtonId::Uf8EncChannelPushLanes) < kLastFiredModSize,
              "g_lastFiredMod must cover every ButtonId");

uint32_t pressKey(int layer, ButtonId id)
{
    return (static_cast<uint32_t>(layer) << 16)
         | static_cast<uint32_t>(static_cast<uint16_t>(id));
}

// ⇨ THE PER-MODE NAV-CROSS FACTORY TABLE — used by the factory seed AND by the
// backfill that teaches an existing config about the 30 per-mode ids. ONE list, or
// the two would drift and a user upgrading would get a different cross than a
// fresh install (Frank 2026-08-18).
// Playhead and Scrub get the plain zoom cross back, because that is what the key
// does when no editing mode is engaged; the four editing modes get the named
// action that mode's half of applyUf1JogNav_ used to run, so nothing changes
// hands out of the box. The centre in Razor and Items is the HELD content drag
// and therefore seeds as Behavior::Hold — a Momentary seed would fire once and
// never let go.
// ⚠ Labels are EMPTY on purpose. The UF1 prints nothing next to the nav cross,
// so a label there is data nobody can ever see, and with labelIsUserSet it would
// additionally stop following the action you bind (Frank 2026-08-18: "wieso sind
// da labels drin? können wir ja gar nirgends anzeigen").
// `shiftAction` (nullptr = leave Shift empty) seeds the key's SHIFT slot. The
// add-to-selection gestures live there rather than inside the plain action, so
// what Shift does is visible in the editor and rebindable like anything else
// (Frank 2026-08-18). An empty Shift slot falls back to Plain at dispatch, so
// the keys without one behave exactly as before.
// `shiftReaper` says the Shift slot is a REAPER action id rather than a builtin.
struct NavSeed { ButtonId id; const char* action; const char* label; Behavior beh;
                 const char* shiftAction; bool shiftReaper = false; };
const NavSeed kNavSeed[] = {
        // Playhead / Scrub: the zoom cross, centre zooms to fit.
        { ButtonId::Uf1NavUpPlayhead,     "zoom_up", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavDownPlayhead,   "zoom_down", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavLeftPlayhead,   "zoom_left", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavRightPlayhead,  "zoom_right", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavCentrePlayhead, "zoom_center", "",            Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavUpScrub,        "zoom_up", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavDownScrub,      "zoom_down", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavLeftScrub,      "zoom_left", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavRightScrub,     "zoom_right", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavCentreScrub,    "zoom_center", "",            Behavior::Momentary , nullptr },
        // Items: prev/next item, item on the track above/below, centre drags.
        { ButtonId::Uf1NavLeftItems,      "jog_item_prev", "", Behavior::Momentary , "jog_item_prev_add" },
        { ButtonId::Uf1NavRightItems,     "jog_item_next", "", Behavior::Momentary , "jog_item_next_add" },
        { ButtonId::Uf1NavUpItems,        "jog_item_track_up", "",  Behavior::Momentary , "jog_item_track_up_add" },
        { ButtonId::Uf1NavDownItems,      "jog_item_track_down", "",  Behavior::Momentary , "jog_item_track_down_add" },
        { ButtonId::Uf1NavCentreItems,    "jog_content_drag", "",           Behavior::Hold , nullptr },
        // Envelope: prev/next point, lane above/below, centre switches what
        // the wheel edits.
        { ButtonId::Uf1NavLeftEnvelope,   "jog_env_point_prev", "",   Behavior::Momentary , "jog_env_point_prev_add" },
        { ButtonId::Uf1NavRightEnvelope,  "jog_env_point_next", "",   Behavior::Momentary , "jog_env_point_next_add" },
        { ButtonId::Uf1NavUpEnvelope,     "jog_env_lane_up", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavDownEnvelope,   "jog_env_lane_down", "", Behavior::Momentary , nullptr },
        // Shift + centre inserts a point at the cursor, REAPER's 40106 "Envelope:
        // Insert new point at current position (do not remove nearby points)"
        // (Frank 2026-09-15, from his own config).
        { ButtonId::Uf1NavCentreEnvelope, "jog_env_target_toggle", "",         Behavior::Toggle , "40106", true },
        // Razor: the four edges, centre takes the whole area and drags it.
        { ButtonId::Uf1NavLeftRazor,      "jog_razor_left", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavRightRazor,     "jog_razor_right", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavUpRazor,        "jog_razor_top", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavDownRazor,      "jog_razor_bottom", "", Behavior::Momentary , nullptr },
        { ButtonId::Uf1NavCentreRazor,    "jog_content_drag", "",           Behavior::Hold , nullptr },
        // Fades: the arrows carry ONE action each that means two things, because
        // the centre switches what the cross is for (aim at a fade / walk the
        // items) exactly the way Envelope's centre switches what the wheel edits.
        // Splitting them into four aim-only and four walk-only actions would put
        // eight bindings on four keys, and the key could still only hold one.
        { ButtonId::Uf1NavLeftFades,      "jog_fade_left", "", Behavior::Momentary , "jog_fade_left_add" },
        { ButtonId::Uf1NavRightFades,     "jog_fade_right", "", Behavior::Momentary , "jog_fade_right_add" },
        { ButtonId::Uf1NavUpFades,        "jog_fade_up", "", Behavior::Momentary , "jog_fade_up_add" },
        { ButtonId::Uf1NavDownFades,      "jog_fade_down", "", Behavior::Momentary , "jog_fade_down_add" },
        { ButtonId::Uf1NavCentreFades,    "jog_fade_nav_toggle", "",        Behavior::Toggle , nullptr },
        // Lanes (plan docs/fixed-lanes-plan.md, Baustein B): ↑ / ↓ step the
        // heard lane, Shift steps the comp area under the cursor; ← / → go to
        // the comp-area or item edges, Shift ← loops there, Shift → is A/B;
        // the centre is a HOLD: tap = play the comp lane, held + wheel = paint,
        // held and let go unturned = nothing (lane_comp_paint); Shift centre is
        // Comp here, needed once to start the comp (Frank 02.10.2026). The UF8's Lanes cross is the same table
        // (seedUf8LanesCross_).
        { ButtonId::Uf1NavUpLanes,        "lane_prev",      "", Behavior::Momentary , "lane_comp_area_up" },
        { ButtonId::Uf1NavDownLanes,      "lane_next",      "", Behavior::Momentary , "lane_comp_area_down" },
        { ButtonId::Uf1NavLeftLanes,      "lane_edge_prev", "", Behavior::Momentary , "lane_loop_here" },
        { ButtonId::Uf1NavRightLanes,     "lane_edge_next", "", Behavior::Momentary , "lane_ab" },
        { ButtonId::Uf1NavCentreLanes,    "lane_comp_paint", "", Behavior::Hold , "lane_comp_here" },
    };

// ---- Factory defaults -----------------------------------------------------

Binding mkBuiltin(const char* name, Behavior b, const char* label,
                  uint8_t r = 255, uint8_t g = 255, uint8_t b_ = 255,
                  int param = 0)
{
    Binding bd;
    bd.behavior = b;
    bd.label    = label;
    bd.color[0] = r; bd.color[1] = g; bd.color[2] = b_;
    bd.inactiveColor[0] = r;
    bd.inactiveColor[1] = g;
    bd.inactiveColor[2] = b_;
    auto& s = bd.shortPress[static_cast<int>(Modifier::Plain)];
    s.type   = ActionType::Builtin;
    s.action = name;
    s.param  = param;
    return bd;
}

// Shift + Layer 1 / 2 / 3 enter the TotalMix / Hue / DynaMount side-car, where that Shift
// slot is still empty: the factory and the v56 upgrade both come through here,
// so an install that already put something there keeps it. (An empty Shift slot
// falls back to the Plain one, the layer switch: empty-modifier-slot rule.)
bool slotIsEmpty_(const ActionSlot& s);   // below, with the slot helpers
void seedShiftLayerSideCars_(std::unordered_map<ButtonId, Binding>& L)
{
    const int S = static_cast<int>(Modifier::Shift);
    const struct { ButtonId id; const char* action; } kSeed[] = {
        { ButtonId::Layer1, "selection_mode_totalmix" },
        { ButtonId::Layer2, "selection_mode_hue" },
        { ButtonId::Layer3, "selection_mode_dynamount" },
    };
    for (const auto& k : kSeed) {
        auto it = L.find(k.id);
        if (it == L.end()) continue;   // no layer key here, nothing to add to
        auto& sh = it->second.shortPress[S];
        if (!slotIsEmpty_(sh)) continue;
        sh.type   = ActionType::Builtin;
        sh.action = k.action;
        sh.param  = 0;
    }
}

// ⛔ A DERIVED SLOT SHOWS WHAT THE KEY DOES — IT DOES NOT SIT THERE EMPTY.
// The UF1's per-view keys (5-8, the two page arrows, the SOFT key × Plugin /
// DAW / Meter / Sends) and the per-mode nav cross (five keys × six jog modes)
// fall back to the physical key when their own slot is empty — uf1RemapForView_
// and its jog twin. That fallback works and stays. What it did to the EDITOR is
// the problem: fourteen of the sixteen per-view slots shipped empty, so the
// pane said "None (disabled)" over keys that page the channel group and pin the
// channel every day, and the only way to learn otherwise was to read the source
// (Frank 2026-09-10: slots 5-8 read empty in DAW view although that is exactly
// where channels 5-8 land on the V-Pots, and he rejected a hover box as the fix
// outright — the value belongs IN the button, not in a tooltip over it.)
//
// So every derived slot is seeded with a COPY of its base. Behaviour does not
// move by a hair: the copy is what the fallback was already resolving to.
// ⚠ COPY, NOT REFERENCE, and that is the trade: once a derived slot holds
// something, that view (or that jog mode) OWNS the key, so a later edit to the
// physical key no longer reaches it. That is the same all-or-nothing a modifier
// set has, and it is the price of the slot being able to show you anything.
// ⚠ ONLY WHERE THE SLOT IS EMPTY. A view that carries its own binding from the
// factory (Plugin's 5-8 opens the preset browser on Shift, Sends' flips to the
// receives) or one the user filled is never touched.
// SEL long press, factory default (Frank 2026-09-30): strip_spill on Plain,
// on. Shared by the factory seed and upgradeBackfillSelLong_.
template <class Bindings>
void seedSelLong_(Bindings& bindings, ButtonId id)
{
    Binding& bd = bindings[id];   // default-creates if missing
    bd.hasLongPress = true;
    auto& lp  = bd.longPress[static_cast<int>(Modifier::Plain)];
    lp.type   = ActionType::Builtin;
    lp.action = "strip_spill";
    lp.label  = "Spill";
}

void fillDerivedUf1Slots_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto seed = [&L1](ButtonId derived, ButtonId base) {
        auto b = L1.bindings.find(base);
        if (b == L1.bindings.end() || !bindingHasAnyAction(b->second)) return;
        Binding& dst = L1.bindings[derived];      // default-creates
        if (bindingHasAnyAction(dst)) return;     // its own, or already seeded
        dst = b->second;
    };
    static const ButtonId kViewBases[] = {
        ButtonId::Uf1FiveToEight, ButtonId::Uf1ArrowLeft,
        ButtonId::Uf1ArrowRight,  ButtonId::Uf1ChannelSoftKey,
    };
    for (const ButtonId base : kViewBases)
        for (int v = 0; v < kUf1ViewCountForKeys; ++v)
            seed(perViewUf1Id(base, v), base);
    static const ButtonId kNavBases[] = {
        ButtonId::Uf1NavUp,    ButtonId::Uf1NavLeft, ButtonId::Uf1NavCentre,
        ButtonId::Uf1NavRight, ButtonId::Uf1NavDown,
    };
    for (const ButtonId base : kNavBases)
        for (int m = 0; m < kUf1JogModeCountForNav; ++m)
            seed(perModeNavId(base, m), base);
}

// ⇨ THE UF8 ZOOM PAD AND ENC PUSH PER ENCODER MODE. Every empty per-mode slot
// gets the physical key's binding of the SAME layer, so each mode does what the
// key did before until the user gives that mode its own (Baustein H, plan
// docs/fixed-lanes-plan.md). All three layers: the UF8 binds per layer, and a
// per-mode slot filled on Layer 1 only would leave Layers 2 and 3 to the
// fallback in uf8RemapForEncMode_, which the editor cannot show. Idempotent: a
// slot that has an action of its own is never touched, so a later run after a
// new mode was appended only fills the new ids.
void fillDerivedUf8EncSlots_(Config& c)
{
    static const ButtonId kBases[] = {
        ButtonId::ZoomUp, ButtonId::ZoomDown, ButtonId::ZoomLeft,
        ButtonId::ZoomRight, ButtonId::ZoomCenter, ButtonId::ChannelPush,
    };
    for (Layer& L : c.layers) {
        for (const ButtonId base : kBases) {
            auto b = L.bindings.find(base);
            if (b == L.bindings.end() || !bindingHasAnyAction(b->second)) continue;
            const Binding src = b->second;
            for (int m = 0; m < kUf8EncModeCountForKeys; ++m) {
                Binding& dst = L.bindings[perEncModeUf8Id(base, m)];
                if (bindingHasAnyAction(dst)) continue;
                dst = src;
            }
        }
    }
}

// ⇨ THE UF8 LANES CROSS (plan Baustein G): the zoom pad and ENC PUSH in the
// encoder mode Lanes, the same table as the UF1's Lanes cross (kNavSeed) and
// ENC PUSH = Comp here (Frank 30.09.2026, decision 8). Every layer, only into
// slots with no action yet, BEFORE fillDerivedUf8EncSlots_ copies the zoom
// bindings into whatever is still empty.
void seedUf8LanesCross_(Config& c)
{
    constexpr int kLanes = kUf8EncModeCountForKeys - 1;    // EncoderMode::Lanes
    // The pad's centre is the HOLD, as on the UF1 (lane_comp_paint): held + encoder
    // paints. ENC PUSH is A/B (turn through the takes, push back to the comp),
    // its hold + turn picks the encoder mode.
    const struct { ButtonId base; const char* action; const char* shift; Behavior beh; } k[] = {
        { ButtonId::ZoomUp,      "lane_prev",       "lane_comp_area_up",   Behavior::Momentary },
        { ButtonId::ZoomDown,    "lane_next",       "lane_comp_area_down", Behavior::Momentary },
        { ButtonId::ZoomLeft,    "lane_edge_prev",  "lane_loop_here",      Behavior::Momentary },
        { ButtonId::ZoomRight,   "lane_edge_next",  "lane_ab",             Behavior::Momentary },
        { ButtonId::ZoomCenter,  "lane_comp_paint", "lane_comp_here",      Behavior::Hold      },
        { ButtonId::ChannelPush, "lane_ab",         nullptr,               Behavior::Momentary },
    };
    for (Layer& L : c.layers)
        for (const auto& e : k) {
            Binding& bd = L.bindings[perEncModeUf8Id(e.base, kLanes)];   // default-creates
            if (bindingHasAnyAction(bd)) continue;
            bd.behavior = e.beh;
            auto& p = bd.shortPress[static_cast<int>(Modifier::Plain)];
            p.type = ActionType::Builtin;
            p.action = e.action;
            if (e.shift) {
                auto& sh = bd.shortPress[static_cast<int>(Modifier::Shift)];
                sh.type = ActionType::Builtin;
                sh.action = e.shift;
            }
        }
}

// ⇨ THE RME SIDE-CAR'S FACTORY BANK: its first own bank (kUf1RmeBankBase) holds
// the four control-room keys. Written only into an EMPTY bank, so a user's own
// layout is never touched (Memory franks-bindings-are-not-factory). Used by the
// seed for a fresh config and by the v42 upgrade for an existing one.
static bool uf1BankSlotEmpty_(const Binding& bd);   // defined below
void seedRmeSideCarBank_(Config& c)
{
    Binding* bank = c.uf1SoftBanks[kUf1RmeBankBase];
    for (int s = 0; s < kUf1SoftBankSlots; ++s)
        if (!uf1BankSlotEmpty_(bank[s])) return;
    bank[0] = mkBuiltin("rme_dim",       Behavior::Momentary, "Dim");
    bank[1] = mkBuiltin("rme_mono",      Behavior::Momentary, "Mono");
    bank[2] = mkBuiltin("rme_speaker_b", Behavior::Momentary, "Speaker B");
    bank[3] = mkBuiltin("rme_talkback",  Behavior::Momentary, "Talkback");
}

// ⇨ DIE ZWEITE HAELFTE DER ERSTEN RME-BANK (Frank 25.09.: "Bank 1: dim, mono,
// speaker b, talkback und dann über 5-8 ext in, main auf fader (zusätzlich),
// totalmix fenster (zusätzlich)"). Die zweite Haelfte ist der Shift-Satz der
// Bank; 5-8 und SHIFT zeigen ihn (RmeSoftKeys). Main und das Fenster liegen
// ausserdem auf MASTER und Nav-Mitte, darum "zusaetzlich". Nur in einen Satz,
// der noch ganz leer ist, auch ohne Beschriftung (Memory
// franks-bindings-are-not-factory). Von der Saat und von v49.
bool slotHasNoData_(const ActionSlot& s);   // defined below
void seedRmeSideCarBankShift_(Config& c)
{
    Binding* bank = c.uf1SoftBanks[kUf1RmeBankBase];
    const int sh = static_cast<int>(Modifier::Shift);
    for (int s = 0; s < kUf1SoftBankSlots; ++s)
        if (!slotHasNoData_(bank[s].shortPress[sh])) return;
    const struct { const char* action; const char* label; } half2[3] = {
        { "rme_ext_in",      "Ext In"   },
        { "rme_fader_main",  "Main"     },
        { "rme_show_window", "TotalMix" },
    };
    for (int s = 0; s < 3; ++s) {
        auto& sp  = bank[s].shortPress[sh];
        sp.type   = ActionType::Builtin;
        sp.action = half2[s].action;
        sp.param  = 0;
        sp.label  = half2[s].label;
    }
}

// ⇨ DIE ZWEITE RME-BANK IST WIEDER LEER. Main lag dort seit dem 21.09. auf dem
// ersten Soft-Key; seit dem 22.09. tut das die MASTER-Taste am Fader selbst, und
// Frank wollte den Soft-Key dafuer zurueck ("den auf softkey seite 2 wieder
// rausnehmen"). Das Builtin `rme_fader_main` bleibt, es ist nur nicht mehr ab
// Werk gesetzt. v45 raeumt es aus einer bestehenden Datei, aber NUR, wenn dort
// noch genau unsere Werksbelegung steht (Memory franks-bindings-are-not-factory).
void unseedRmeSideCarBank2_(Config& c)
{
    Binding* bank = c.uf1SoftBanks[kUf1RmeBankBase + 1];
    const Binding factory = mkBuiltin("rme_fader_main", Behavior::Momentary, "Main");
    const auto& s0 = bank[0].shortPress[static_cast<int>(Modifier::Plain)];
    const auto& f0 = factory.shortPress[static_cast<int>(Modifier::Plain)];
    if (s0.type != f0.type || s0.action != f0.action || bank[0].label != factory.label)
        return;
    for (int s = 1; s < kUf1SoftBankSlots; ++s)
        if (!uf1BankSlotEmpty_(bank[s])) return;   // der Nutzer hat die Bank ausgebaut
    bank[0] = Binding{};
}

// Hat diese Bank weder einen belegten Slot noch eine dynamische Art?
static bool uf1BankUntouched_(const Config& c, int b)
{
    for (int s = 0; s < kUf1SoftBankSlots; ++s)
        if (!uf1BankSlotEmpty_(c.uf1SoftBanks[b][s])) return false;
    for (int m = 0; m < kSoftKeyModifierSets; ++m)
        if (c.uf1SoftBankDynamic[b][m] != DynamicBankKind::None) return false;
    return true;
}

// Second and third: TotalMix' snapshots and layouts as dynamic banks (Frank
// 22.09.). Same rule, only into a bank with no slot and no kind of its own.
// ⇨ SIE SASSEN EINEN TAG LANG AUF 3 UND 4, weil Main auf 2 lag. Das ist weg
// (unseedRmeSideCarBank2_), also ruecken sie auf, sonst blaettert man ueber eine
// leere Seite (Frank 22.09.). v46 zieht eine bestehende Datei nach.
// ⛔ UND NUR, WENN DIE ART IM SIDE-CAR NOCH NIRGENDS LIEGT. Die Saat sah bis
// 22.09. abends nur ihre Zielbank an: als die Baenke von 3/4 auf 2/3 rutschten,
// setzte sie die Snapshots auf 2, waehrend die alte Fassung auf 3 stehen blieb,
// und Frank hatte sie zweimal nebeneinander ("jetzt hab ich 2x snapshots").
static bool uf1RmeKindPlaced_(const Config& c, DynamicBankKind k)
{
    for (int r = 0; r < kUf1RmeBankCount; ++r)
        for (int m = 0; m < kSoftKeyModifierSets; ++m)
            if (c.uf1SoftBankDynamic[kUf1RmeBankBase + r][m] == k) return true;
    return false;
}

void seedRmeSideCarBank23_(Config& c)
{
    const DynamicBankKind kinds[2] = { DynamicBankKind::RmeSnapshots,
                                       DynamicBankKind::RmeLayouts };
    for (int k = 0; k < 2; ++k) {
        const int b = kUf1RmeBankBase + 1 + k;
        if (uf1BankUntouched_(c, b) && !uf1RmeKindPlaced_(c, kinds[k]))
            c.uf1SoftBankDynamic[b][0] = kinds[k];
    }
}

// Aufraeumen nach dem Umzug: jede RME-Bank, die NUR eine der beiden Arten traegt
// (kein eigener Slot, kein zweiter Modifier-Satz, kein Name), ist unsere Saat und
// wird geloescht; danach liegen Snapshots auf 2 und Layouts auf 3. Eine Bank, in
// der der Nutzer etwas hat, bleibt unberuehrt -- dann bleibt auch das Duplikat
// stehen, und das ist seine Entscheidung, nicht unsere.
void tidyRmeSideCarDynBanks_(Config& c)
{
    for (int r = 0; r < kUf1RmeBankCount; ++r) {
        const int b = kUf1RmeBankBase + r;
        const auto k0 = c.uf1SoftBankDynamic[b][0];
        if (k0 != DynamicBankKind::RmeSnapshots && k0 != DynamicBankKind::RmeLayouts)
            continue;
        bool ours = true;
        for (int m = 1; m < kSoftKeyModifierSets && ours; ++m)
            if (c.uf1SoftBankDynamic[b][m] != DynamicBankKind::None) ours = false;
        for (int s = 0; s < kUf1SoftBankSlots && ours; ++s)
            if (!uf1BankSlotEmpty_(c.uf1SoftBanks[b][s])) ours = false;
        for (int m = 0; m < kSoftKeyModifierSets && ours; ++m)
            if (!c.uf1SoftBankName[b][m].empty()) ours = false;
        if (ours) c.uf1SoftBankDynamic[b][0] = DynamicBankKind::None;
    }
    seedRmeSideCarBank23_(c);
}

// v45 hatte sie auf 3 und 4 gesetzt. Nur verschieben, wenn dort noch genau das
// steht und die Ziele frei sind; sonst hat der Nutzer die Baenke selbst belegt.
void moveRmeSideCarBanks34to23_(Config& c)
{
    const int b3 = kUf1RmeBankBase + 2, b4 = kUf1RmeBankBase + 3;
    const int t2 = kUf1RmeBankBase + 1, t3 = b3;
    if (c.uf1SoftBankDynamic[b3][0] != DynamicBankKind::RmeSnapshots
        || c.uf1SoftBankDynamic[b4][0] != DynamicBankKind::RmeLayouts)
        return;
    if (!uf1BankUntouched_(c, t2)) return;
    for (int m = 1; m < kSoftKeyModifierSets; ++m)
        if (c.uf1SoftBankDynamic[b3][m] != DynamicBankKind::None
            || c.uf1SoftBankDynamic[b4][m] != DynamicBankKind::None)
            return;
    for (int s = 0; s < kUf1SoftBankSlots; ++s)
        if (!uf1BankSlotEmpty_(c.uf1SoftBanks[b3][s])
            || !uf1BankSlotEmpty_(c.uf1SoftBanks[b4][s]))
            return;
    c.uf1SoftBankDynamic[t2][0] = DynamicBankKind::RmeSnapshots;
    c.uf1SoftBankDynamic[t3][0] = DynamicBankKind::RmeLayouts;
    c.uf1SoftBankDynamic[b4][0] = DynamicBankKind::None;
    // Die Namen ziehen mit, falls welche vergeben wurden.
    for (int m = 0; m < kSoftKeyModifierSets; ++m) {
        c.uf1SoftBankName[t2][m] = c.uf1SoftBankName[b3][m];
        c.uf1SoftBankName[t3][m] = c.uf1SoftBankName[b4][m];
        c.uf1SoftBankName[b4][m].clear();
    }
}

void seedFactoryDefaults_(Config& c)
{
    crumb_("seed: enter");
    // `c = Config{}` materialises the temporary on the stack, and
    // sizeof(Config) is 937 KB against Windows's 1 MB main-thread stack —
    // MSVC's prologue probes the whole frame before the first instruction,
    // so this crashes in __chkstk with no breadcrumb (0xc00000fd). 699a0d0
    // heap-allocated every named Config local for exactly this reason but
    // could not see this one: it was a temporary, and at the time Config
    // was 578 KB and fit. The UF1 fields took sizeof(Binding) from 1336 to
    // 1984 bytes, which is what pushed it over. Move-assign from the heap:
    // Config is maps and vectors, so the move itself is cheap.
    { auto fresh = std::make_unique<Config>(); c = std::move(*fresh); }
    crumb_("seed: fresh Config done");
    c.version     = 2;
    c.activeLayer = 0;
    c.layers[0].name = "Layer 1";
    c.layers[1].name = "Layer 2";
    c.layers[2].name = "Layer 3";
    crumb_("seed: layer names set");

    // Layer-select bindings live on ALL three layers so the user can
    // always navigate back even on the otherwise-empty Layer 2/3
    // scaffolds. Each press commits through setActiveLayer → persists.
    // Layer button LED state is driven by main.cpp's pushUf8GlobalLeds
    // based on getActiveLayer().
    for (int li = 0; li < 3; ++li) {
        auto& L = c.layers[li].bindings;
        L[ButtonId::Layer1] = mkBuiltin("layer_select_1", Behavior::Momentary, "LAYER 1");
        L[ButtonId::Layer2] = mkBuiltin("layer_select_2", Behavior::Momentary, "LAYER 2");
        L[ButtonId::Layer3] = mkBuiltin("layer_select_3", Behavior::Momentary, "LAYER 3");
        // ⇨ SHIFT + LAYER = THE UF8 SIDE-CARS (Frank 29.10.2026,
        // docs/orc-uf8-plan.md 2.2): 2 Hue, 3 DynaMount; 1 is TotalMix once the
        // UF8 has it in REAPER. The same keys as in ORC, where Layer alone does it.
        seedShiftLayerSideCars_(L);
    }

    auto& L1 = c.layers[0].bindings;

    // Fine / Shift modifier (hold).
    L1[ButtonId::Fine] = mkBuiltin("fine_modifier", Behavior::Hold, "FINE");

    // Encoder modes (momentary press = enter mode).
    // ⇨ BOUND AGAIN SINCE 2026-09-02. These four shipped UNBOUND from
    // 2026-05-19 so the factory layout matched SSL 360° — no encoder-mode LED
    // lit, the encoder on Channel-Select. The cost was three printed keys and
    // an encoder push that did nothing at all out of the box, which reads as
    // broken rather than as clean (Frank 2026-09-02). Each now carries the mode
    // its silk-screen names, and the push opens the focused plug-in like the
    // UC1's and the UF1's pushes already did.
    L1[ButtonId::Nav]         = mkBuiltin("marker_overlay_toggle", Behavior::Toggle,    "NAV");
    L1[ButtonId::Nudge]       = mkBuiltin("encoder_nudge",         Behavior::Momentary, "NUDGE");
    L1[ButtonId::EncFocus]    = mkBuiltin("encoder_last_param",    Behavior::Momentary, "FOCUS");
    L1[ButtonId::ChannelPush] = mkBuiltin("show_focused_plugin_gui", Behavior::Momentary, "ENC PUSH");

    // ⇨ AND THE SELECTION-MODE ROW. Same story: NORM / REC / AUTO are printed
    // on the unit and shipped unbound "so users opt in", which meant three keys
    // that did nothing. REC gets REC + MON rather than plain REC: arm plus
    // monitor is the one people reach for (Frank 2026-09-02). Momentary, not
    // Toggle — each builtin owns the mode state and reports it back for the
    // LED, so a second state in the binding would be a second writer.
    L1[ButtonId::SelectionNorm] = mkBuiltin("selection_mode_norm",    Behavior::Momentary, "NORM");
    L1[ButtonId::SelectionRec]  = mkBuiltin("selection_mode_rec_mon", Behavior::Momentary, "REC");
    L1[ButtonId::SelectionAuto] = mkBuiltin("selection_mode_auto",    Behavior::Momentary, "AUTO");

    // Channel encoder rotation. Plain = mode-dispatch (preserves the
    // legacy Nav/Nudge/Focus/Instance mode system). Shift = direct
    // instance cycle (was hardcoded). Cmd / Ctrl = unbound, user picks
    // any builtin in Settings → Bindings → Channel Encoder.
    {
        auto& ce = L1[ButtonId::ChannelEncoder];
        ce.behavior = Behavior::Momentary;
        ce.label    = "Encoder";
        auto& spPlain = ce.shortPress[static_cast<int>(Modifier::Plain)];
        spPlain.type   = ActionType::Builtin;
        spPlain.action = "encoder_mode_dispatch";
        auto& spShift = ce.shortPress[static_cast<int>(Modifier::Shift)];
        spShift.type   = ActionType::Builtin;
        spShift.action = "instance_cycle";
    }

    // UC1 Encoder 1 rotation. Plain = track_scroll (the pre-bind
    // hardcoded "step focused-track + force CS focus + UC1 setFocusedTrack"
    // behaviour, now a builtin). Shift = instance_cycle for symmetry
    // with Encoder 2. Cmd/Ctrl free.
    {
        auto& e1 = L1[ButtonId::Uc1Encoder1];
        e1.behavior = Behavior::Momentary;
        e1.label    = "UC1 Enc 1";
        auto& spPlain = e1.shortPress[static_cast<int>(Modifier::Plain)];
        spPlain.type   = ActionType::Builtin;
        spPlain.action = "track_scroll";
        auto& spShift = e1.shortPress[static_cast<int>(Modifier::Shift)];
        spShift.type   = ActionType::Builtin;
        spShift.action = "instance_cycle";
    }

    // UC1 Encoder 2 rotation. Plain = BC track scroll (legacy default
    // SSL behaviour). Shift = instance cycle with the new instance
    // carousel. Cmd/Ctrl free.
    {
        auto& e2 = L1[ButtonId::Uc1Encoder2];
        e2.behavior = Behavior::Momentary;
        e2.label    = "UC1 Enc 2";
        auto& spPlain = e2.shortPress[static_cast<int>(Modifier::Plain)];
        spPlain.type   = ActionType::Builtin;
        spPlain.action = "bc_track_scroll";
        auto& spShift = e2.shortPress[static_cast<int>(Modifier::Shift)];
        spShift.type   = ActionType::Builtin;
        spShift.action = "instance_cycle";
    }

    // UC1 Encoder 2 push. Plain = toggle floating GUI of the focused
    // plug-in instance. Mode-specific behaviour (Presets confirm,
    // ExtFuncs toggle, Transport exit) is handled inside UC1Surface
    // before dispatch ever runs.
    L1[ButtonId::Uc1Encoder2Push] =
        mkBuiltin("show_focused_plugin_gui", Behavior::Momentary, "");

    // UC1 Magnifier (CCP 0x13). No factory action — user assigns it via
    // Settings → Bindings → UC1. Behavior::Momentary so a one-shot
    // builtin fires on press; user can switch to Toggle in the editor
    // and the LedOverride visualises the toggle state on the mockup.
    {
        auto& mg = L1[ButtonId::Uc1Magnifier];
        mg.behavior = Behavior::Momentary;
        mg.label    = "MAGNIFY";
    }

    // UC1 360 button — factory default mirrors UF8's Btn360
    // (`mixer_toggle`) so the physical button behaves as it did before
    // it became bindable. Independent slot from UF8's Btn360: rebinding
    // one does not affect the other.
    L1[ButtonId::Uc1Btn360] =
        mkBuiltin("mixer_toggle", Behavior::Momentary, "360");

    // Automation row — one builtin per mode. Factory colours all white;
    // the user sets each LED themselves via Settings → Bindings (Frank
    // 2026-05-07: explicitly does NOT want hardware-default colours
    // imposed). The hardware LED table in Protocol.cpp is now only a
    // fallback for the rare 2-arg buildUf8GlobalLed call paths that
    // bypass resolveLed_.
    L1[ButtonId::AutoOff]   = mkBuiltin("auto_off",   Behavior::Momentary, "OFF");
    L1[ButtonId::AutoRead]  = mkBuiltin("auto_read",  Behavior::Momentary, "READ");
    L1[ButtonId::AutoWrite] = mkBuiltin("auto_write", Behavior::Momentary, "WRITE");
    L1[ButtonId::AutoTrim]  = mkBuiltin("auto_trim",  Behavior::Momentary, "TRIM");
    L1[ButtonId::AutoLatch] = mkBuiltin("auto_latch", Behavior::Momentary, "LATCH");
    L1[ButtonId::AutoTouch] = mkBuiltin("auto_touch", Behavior::Momentary, "TOUCH");

    // Zoom pad — bundled builtins. Factory colours all white; user
    // chooses per LED.
    L1[ButtonId::ZoomUp]     = mkBuiltin("zoom_up",     Behavior::Momentary, "ZOOM UP");
    L1[ButtonId::ZoomDown]   = mkBuiltin("zoom_down",   Behavior::Momentary, "ZOOM DOWN");
    L1[ButtonId::ZoomLeft]   = mkBuiltin("zoom_left",   Behavior::Momentary, "ZOOM LEFT");
    L1[ButtonId::ZoomRight]  = mkBuiltin("zoom_right",  Behavior::Momentary, "ZOOM RIGHT");
    L1[ButtonId::ZoomCenter] = mkBuiltin("zoom_center", Behavior::Momentary, "FIT");

    // Mode toggles.
    L1[ButtonId::Flip]      = mkBuiltin("flip",                  Behavior::Toggle,    "FLIP");
    L1[ButtonId::PluginBtn] = mkBuiltin("ssl_strip_mode_toggle", Behavior::Toggle,    "PLUGIN");
    L1[ButtonId::Btn360]    = mkBuiltin("mixer_toggle",          Behavior::Momentary, "360");
    // ⇨ PAN IS PAN AGAIN, since 2026-09-02. It carried the Nav-Mode toggle from
    // Phase 2.8 onward, for the good reason that nothing else did — the NAV key
    // beside the encoder shipped unbound. Now that NAV carries it, two keys were
    // doing the same thing and the one with PAN printed on it was the wrong one
    // (Frank: "das ist V-Pot zu Pan bei mir! Muss es auch ab werk sein").
    L1[ButtonId::Pan]       = mkBuiltin("pan_force", Behavior::Toggle, "PAN");

    // Shift+Plugin: UF8 Plug-in Mode — the eight strips become the strips of a
    // single learned plug-in. It shipped on no key at all, which meant the one
    // mode that turns the whole surface into an instrument was the one you had
    // to go and bind yourself (Frank 2026-09-04). The PLUGIN key is where it
    // belongs: plain is the SSL strip on the UC1's terms, Shift is the whole UF8
    // given over to one plug-in.
    // ⚠ This TAKES the slot from ssl_strip_mode_toggle_with_gui, which had it
    // and is still reachable from the Bindings editor and the Plug-in Ops
    // factory bank. Frank's own bindings.json is not the factory state, so an
    // existing install keeps whatever is on that key until it is reset.
    {
        auto& spShift = L1[ButtonId::PluginBtn]
            .shortPress[static_cast<int>(Modifier::Shift)];
        spShift.type   = ActionType::Builtin;
        spShift.action = "uf8_plugin_mode_toggle";
        spShift.param  = 0;
        spShift.label  = "UF8 PLG";
    }

    // Shift+360 → toggle the Learn-HUD (focused plug-in's assignments). Plain
    // 360 stays the Plug-in Mixer toggle. Mirrored onto the UC1 360 button so
    // the gesture works from either surface. Frank 2026-06-16.
    for (ButtonId id : { ButtonId::Btn360, ButtonId::Uc1Btn360 }) {
        auto& spShift = L1[id].shortPress[static_cast<int>(Modifier::Shift)];
        spShift.type   = ActionType::Builtin;
        spShift.action = "learn_hud_toggle";
        spShift.param  = 0;
        spShift.label  = "LEARN";
    }

    // Flip long-press routes the focused track's sends/receives onto
    // V-Pots: long alone = sends (LED green when active), long+Shift =
    // receives (LED red). Behavior must be Momentary for long-press to
    // arm; the regular FLIP toggle still works on a quick press.
    {
        auto& fl = L1[ButtonId::Flip];
        fl.behavior     = Behavior::Momentary;
        fl.hasLongPress = true;
        auto& lpPlain = fl.longPress[static_cast<int>(Modifier::Plain)];
        lpPlain.type   = ActionType::Builtin;
        lpPlain.action = "send_this";
        lpPlain.param  = 1;   // Flip → V-Pots (this track's sends spread across V-Pots)
        auto& lpShift = fl.longPress[static_cast<int>(Modifier::Shift)];
        lpShift.type   = ActionType::Builtin;
        lpShift.action = "recv_this";
        lpShift.param  = 1;
    }

    // Send/Plugin row — each button switches to the matching send
    // index. Plain = Send N for all tracks, Shift+ = Receive N. Param
    // 0 routes onto Faders by default; the user can flip onto V-Pots
    // via the per-binding "Flip" checkbox.
    static const ButtonId kSendPluginIds[8] = {
        ButtonId::SendPlugin1, ButtonId::SendPlugin2,
        ButtonId::SendPlugin3, ButtonId::SendPlugin4,
        ButtonId::SendPlugin5, ButtonId::SendPlugin6,
        ButtonId::SendPlugin7, ButtonId::SendPlugin8,
    };
    for (int i = 0; i < 8; ++i) {
        char nameSend[20], nameRecv[20], label[8];
        snprintf(nameSend, sizeof(nameSend), "send_all_%d", i + 1);
        snprintf(nameRecv, sizeof(nameRecv), "recv_all_%d", i + 1);
        snprintf(label,    sizeof(label),    "S/P %d",    i + 1);
        Binding bd;
        bd.behavior = Behavior::Momentary;
        bd.label    = label;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Builtin;
        sp.action = nameSend;
        sp.param  = 0;   // default: Faders
        auto& shft = bd.shortPress[static_cast<int>(Modifier::Shift)];
        shft.type   = ActionType::Builtin;
        shft.action = nameRecv;
        shft.param  = 0;
        L1[kSendPluginIds[i]] = bd;
    }

    // CHANNEL — defaults to "home": one press clears every routing
    // toggle (send/recv on V-Pots and Faders) so the strips return to
    // their normal track-volume + pan view.
    L1[ButtonId::Channel] = mkBuiltin("home", Behavior::Momentary, "HOME");

    // Top-soft-keys (one per strip, above the V-Pots) — default to the
    // SSL Channel-Strip plug-in's softkey-focus behaviour. param =
    // strip 0..7. Press fires `ssl_softkey` which looks up the
    // current PAGE bank + focused-domain plugin map and calls
    // setFocus on the slot's linkIdx — same as SSL 360°.
    static const ButtonId kTopSoftKeyIds[8] = {
        ButtonId::TopSoftKey1, ButtonId::TopSoftKey2,
        ButtonId::TopSoftKey3, ButtonId::TopSoftKey4,
        ButtonId::TopSoftKey5, ButtonId::TopSoftKey6,
        ButtonId::TopSoftKey7, ButtonId::TopSoftKey8,
    };
    for (int i = 0; i < 8; ++i) {
        char label[12];
        snprintf(label, sizeof(label), "Soft-Key %d", i + 1);
        L1[kTopSoftKeyIds[i]] = mkBuiltin("ssl_softkey",
                                          Behavior::Momentary, label,
                                          255, 255, 255, /*param*/ i);
    }

    // Soft-Key Bank selectors (V-POT + Soft 1..5). All three layers
    // get the same factory binding — the handler picks SSL plug-in
    // bank or user-Quick sub-bank automatically based on whether a
    // Quick is engaged. Without entries on L2/L3 the buttons were
    // dead there (Frank's complaint, 2026-05-13).
    static const ButtonId kBankIds[6] = {
        ButtonId::VPotBank,
        ButtonId::SoftKey1Bank, ButtonId::SoftKey2Bank,
        ButtonId::SoftKey3Bank, ButtonId::SoftKey4Bank,
        ButtonId::SoftKey5Bank,
    };
    static const char* kBankLabels[6] = {
        "V-POT", "BANK 1", "BANK 2", "BANK 3", "BANK 4", "BANK 5",
    };
    for (int li = 0; li < 3; ++li) {
        auto& L = c.layers[li].bindings;
        for (int i = 0; i < 6; ++i) {
            L[kBankIds[i]] = mkBuiltin("softkey_bank_select",
                                       Behavior::Momentary, kBankLabels[i],
                                       255, 255, 255, /*param*/ i);
        }
    }

    // Quick keys on Layer 1: Q1/Q2 stay hardcoded SSL CS/BC focus —
    // exact pre-2026-05-13 behaviour (Momentary, no user-Quick engage).
    // Q3 is the only user-fillable Quick on Layer 1; defaults to
    // softkey_bank_3 (= L1 Q3 direct jump, always-engage).
    L1[ButtonId::Quick1] = mkBuiltin("domain_cs",      Behavior::Momentary, "CS");
    L1[ButtonId::Quick2] = mkBuiltin("domain_bc",      Behavior::Momentary, "BC");
    L1[ButtonId::Quick3] = mkBuiltin("softkey_bank_3", Behavior::Momentary, "Q3");

    // Bank scroll (8-strip) and soft-key bank navigation (page).
    L1[ButtonId::BankLeft]  = mkBuiltin("bank_left",  Behavior::Momentary, "BANK <");
    L1[ButtonId::BankRight] = mkBuiltin("bank_right", Behavior::Momentary, "BANK >");
    L1[ButtonId::PageLeft]  = mkBuiltin("page_left",  Behavior::Momentary, "PAGE <");
    L1[ButtonId::PageRight] = mkBuiltin("page_right", Behavior::Momentary, "PAGE >");

    // Layer 2 + 3 — Quick buttons engage the matching (Layer, Quick)
    // user position via the softkey_bank_N direct-jump builtin.
    // Without these factory entries the LED resolver returns Off
    // ("no binding → dark", Frank 2026-05-07) and pressing Q1/Q2/Q3
    // has no effect.
    //   L2 Q1=softkey_bank_4, Q2=5, Q3=6
    //   L3 Q1=softkey_bank_7, Q2=8, Q3=9
    for (int li = 1; li <= 2; ++li) {
        auto& L = c.layers[li].bindings;
        char nA[24], nB[24], nC[24];
        snprintf(nA, sizeof(nA), "softkey_bank_%d", li * 3 + 1);
        snprintf(nB, sizeof(nB), "softkey_bank_%d", li * 3 + 2);
        snprintf(nC, sizeof(nC), "softkey_bank_%d", li * 3 + 3);
        L[ButtonId::Quick1] = mkBuiltin(nA, Behavior::Momentary, "Q1");
        L[ButtonId::Quick2] = mkBuiltin(nB, Behavior::Momentary, "Q2");
        L[ButtonId::Quick3] = mkBuiltin(nC, Behavior::Momentary, "Q3");
    }

    // ---- UF1 buttons (Phase 1) -----------------------------------------
    // Primary transport + Cycle/Click default to STOCK REAPER actions and
    // stay user-rebindable (Frank 2026-07-30 "reaper actions als default").
    // No bespoke uf1_* builtins — REAPER already owns these
    // ([[feedback-dont-reinvent-reaper-builtins]]). Solo/Cut/Sel are the
    // exception: NOT seeded, fired natively on the focused track from
    // onUf1Event's direct handler (locked, not rebindable).
    {
        auto mkReaper = [](const char* id, const char* label) {
            Binding bd; bd.behavior = Behavior::Momentary; bd.label = label;
            auto& s = bd.shortPress[static_cast<int>(Modifier::Plain)];
            s.type = ActionType::Reaper; s.action = id;
            return bd;
        };
        // Transport: Play 1007 / Stop 1016 / Record 1013; RWD = Go to start
        // of project 40042 / FFW = Go to end of project 40043.
        L1[ButtonId::Uf1Play] = mkReaper("1007",  "PLAY");
        L1[ButtonId::Uf1Stop] = mkReaper("1016",  "STOP");
        L1[ButtonId::Uf1Rec]  = mkReaper("1013",  "REC");
        L1[ButtonId::Uf1Rwd]  = mkReaper("40042", "RWD");
        L1[ButtonId::Uf1Ffw]  = mkReaper("40043", "FFW");
        L1[ButtonId::Uf1Cycle] = mkReaper("1068",  "CYCLE");
        L1[ButtonId::Uf1Click] = mkReaper("40364", "CLICK");
    }
    // 360 key defaults to the UF1 time-display format step (rea-sixty
    // built-in — REAPER has no equivalent). Rebindable like any other.
    L1[ButtonId::Uf1Btn360] = mkBuiltin("uf1_time_display_step",
                                        Behavior::Momentary, "360\xC2\xB0");
    // NAV cross defaults to ZOOM (Frank 2026-07-30: "nav macht schon Sinn"),
    // Up/Down/Left/Right → zoom in that axis, Centre → zoom-to-fit. Global
    // REAPER-view actions, rebindable like any other UF1 control.
    L1[ButtonId::Uf1NavUp]     = mkBuiltin("jog_nav_up",     Behavior::Momentary, "JOG \xE2\x96\xB2");
    L1[ButtonId::Uf1NavDown]   = mkBuiltin("jog_nav_down",   Behavior::Momentary, "JOG \xE2\x96\xBC");
    L1[ButtonId::Uf1NavLeft]   = mkBuiltin("jog_nav_left",   Behavior::Momentary, "JOG \xE2\x97\x82");
    L1[ButtonId::Uf1NavRight]  = mkBuiltin("jog_nav_right",  Behavior::Momentary, "JOG \xE2\x96\xB8");
    L1[ButtonId::Uf1NavCentre] = mkBuiltin("jog_nav_center", Behavior::Momentary, "FOCUS");
    // ⇨ AND THE SAME CROSS, ONCE PER JOG MODE (Frank 2026-08-18).
    // The five ids above stay as the never-dispatched fallback; the remap in
    // main.cpp sends every press to the id of the ACTIVE mode, which is what
    // these seed. Playhead gets the plain zoom cross back, because that is what
    // the key does when no editing mode is engaged ("Playhead = standard-
    // belegung"); the four editing modes get the named action that mode's half
    // of applyUf1JogNav_ used to run, so out of the box nothing changes hands.
    // The centre in Razor and Items is the HELD content drag, so it seeds with
    // Behavior::Hold — a Momentary seed there would fire once and never let go.
    for (const auto& n : kNavSeed) {
        // Green ACTIVE, the default white stays for inactive. The cross lights
        // green when its mode has something picked (razor edge, envelope points,
        // a held item drag, the fade edge), and that colour belongs in the
        // BINDING so the editor can show it and the user can change it. It used
        // to be a constant inside the painter, which is why the editor had
        // nothing to display (Frank 2026-08-20).
        L1[n.id] = mkBuiltin(n.action, n.beh, n.label);
        L1[n.id].color[0] = 0x00; L1[n.id].color[1] = 0xFF; L1[n.id].color[2] = 0x66;
        if (n.shiftAction) {
            auto& sh = L1[n.id].shortPress[static_cast<int>(Modifier::Shift)];
            sh.type   = n.shiftReaper ? ActionType::Reaper : ActionType::Builtin;
            sh.action = n.shiftAction;
        }
    }
    // Controls that used to be HARDCODED fall-throughs in onUf1Event now ship
    // as real, rebindable factory defaults (their worker-safe builtins live in
    // main.cpp) so the bindings editor shows the action instead of "none":
    //  · SHIFT   → mod_shift  (Hold — same shared Shift modifier as UF8/UC1,
    //                          incl. the double-click Fine latch).
    //  · ENC push→ show_focused_plugin_gui (toggle the focused plug-in GUI).
    //  · FLIP    → uf1_flip / MASTER → uf1_master (Toggle; LED = state).
    //  · 5-8     → uf1_five_to_eight (DAW channel group 1-4/5-8 · Sends window).
    //  · V-Pot 1-4 push → uf1_vpot_reset (param 0..3 = which V-Pot).
    //  · Bank ◄ ►→ uf1_bank_step  (param -1/+1 = ±8 tracks).
    //  · Page ◄ ►→ uf1_page_step  (param -1/+1 = soft-key bank / plug-in page),
    //                          LONG press → uf1_dyn_bank_page (inside a dynamic
    //                          bank).
    L1[ButtonId::Uf1Shift]       = mkBuiltin("mod_shift",              Behavior::Hold,      "SHIFT");
    L1[ButtonId::Uf1ChannelPush] = mkBuiltin("show_focused_plugin_gui", Behavior::Momentary, "ENC PUSH");
    // …plus a LONG-PRESS on the channel encoder → back to Channel Select
    // (Frank 2026-07-31). Short push still toggles the plug-in GUI; a hold
    // past the long-press threshold snaps the UF1 encoder home. Fully
    // rebindable/clearable like any other long-press slot.
    {
        Binding& encPush   = L1[ButtonId::Uf1ChannelPush];
        encPush.hasLongPress = true;
        auto& lp   = encPush.longPress[static_cast<int>(Modifier::Plain)];
        lp.type    = ActionType::Builtin;
        lp.action  = "uf1_encoder_ch_select";
    }
    // The single SOFT key above the fader display. It shipped unbound — the
    // only free key in that cluster, and the only one with an LED going spare.
    // Pin Set is the UF1-shaped default (Frank 2026-08-10): the UF1 is the
    // surface that PARKS on a Focus Set, and the key sits directly above the
    // track name that changes when you pin. Toggle → the LED shows pinned.
    // User-rebindable like every other key; see upgradeBackfillUf1SoftKey_
    // for why an existing config gets it without losing an own assignment.
    L1[ButtonId::Uf1ChannelSoftKey] =
        mkBuiltin("focus_set_toggle_uf1_channel", Behavior::Toggle, "Focus Chan");
    L1[ButtonId::Uf1Flip]        = mkBuiltin("uf1_flip",              Behavior::Toggle,    "FLIP");
    L1[ButtonId::Uf1Master]      = mkBuiltin("uf1_master",            Behavior::Toggle,    "MASTER");
    L1[ButtonId::Uf1FiveToEight] = mkBuiltin("uf1_five_to_eight",     Behavior::Momentary, "5-8");
    // The knob above the fader: its push centres pan, or resets the Sticky pin
    // sitting there. Hardcoded and UNBOUND until 2026-09-10, which is why the
    // editor showed an empty SHORT PRESS over a key that works every day.
    // (A long press briefly carried a Pan/parameter toggle the same day; the
    // parameter mirroring it switched came straight back out, so the long press
    // is free again.)
    L1[ButtonId::Uf1VpotAbovePush] =
        mkBuiltin("uf1_above_vpot_push", Behavior::Momentary, "V-POT PUSH");
    L1[ButtonId::Uf1Vpot1Push]   = mkBuiltin("uf1_vpot_reset", Behavior::Momentary, "V-POT 1 PUSH", 255, 255, 255, 0);
    L1[ButtonId::Uf1Vpot2Push]   = mkBuiltin("uf1_vpot_reset", Behavior::Momentary, "V-POT 2 PUSH", 255, 255, 255, 1);
    L1[ButtonId::Uf1Vpot3Push]   = mkBuiltin("uf1_vpot_reset", Behavior::Momentary, "V-POT 3 PUSH", 255, 255, 255, 2);
    L1[ButtonId::Uf1Vpot4Push]   = mkBuiltin("uf1_vpot_reset", Behavior::Momentary, "V-POT 4 PUSH", 255, 255, 255, 3);
    L1[ButtonId::Uf1BankLeft]    = mkBuiltin("uf1_bank_step", Behavior::Momentary, "BANK \xE2\x97\x82", 255, 255, 255, -1);
    L1[ButtonId::Uf1BankRight]   = mkBuiltin("uf1_bank_step", Behavior::Momentary, "BANK \xE2\x96\xB8", 255, 255, 255, +1);
    L1[ButtonId::Uf1ArrowLeft]   = mkBuiltin("uf1_page_step", Behavior::Momentary, "PAGE \xE2\x97\x82", 255, 255, 255, -1);
    L1[ButtonId::Uf1ArrowRight]  = mkBuiltin("uf1_page_step", Behavior::Momentary, "PAGE \xE2\x96\xB8", 255, 255, 255, +1);
    // …and their LONG press pages INSIDE a dynamic soft-key bank. Two paging
    // levels on one key pair: short = which bank, long = which page of it. See
    // upgradeBackfillUf1ArrowLongPress_ for how an existing config gets it.
    {
        struct ArrowLp { ButtonId id; int param; };
        for (const ArrowLp& a : { ArrowLp{ButtonId::Uf1ArrowLeft,  -1},
                                  ArrowLp{ButtonId::Uf1ArrowRight, +1} }) {
            Binding& bd = L1[a.id];
            bd.hasLongPress = true;
            auto& lp  = bd.longPress[static_cast<int>(Modifier::Plain)];
            lp.type   = ActionType::Builtin;
            lp.action = "uf1_dyn_bank_page";
            lp.param  = a.param;
        }
    }
    // Secondary transport +SHIFT = the 6 REAPER automation modes. The SSL UF1
    // silk labels (OFF/READ/WRT/TRIM/LTCH/TCH) ARE this mapping (Frank 2026-07-31
    // "steht schon in den abkürzungen der buttons"). Only the SHIFT slot is set —
    // Plain stays user-bindable; the modifier-aware LED lights the active mode.
    {
        struct AutoSeed { ButtonId id; const char* action; const char* label; };
        static const AutoSeed kAuto[6] = {
            { ButtonId::Uf1SecLeft,  "auto_off",   "OFF"  },
            { ButtonId::Uf1SecRight, "auto_read",  "READ" },
            { ButtonId::Uf1Cycle,    "auto_write", "WRT"  },
            { ButtonId::Uf1Click,    "auto_trim",  "TRIM" },
            { ButtonId::Uf1SecKey1,  "auto_latch", "LTCH" },
            { ButtonId::Uf1SecKey2,  "auto_touch", "TCH"  },
        };
        for (const auto& a : kAuto) {
            auto& sp = L1[a.id].shortPress[static_cast<int>(Modifier::Shift)];
            sp.type   = ActionType::Builtin;
            sp.action = a.action;
            sp.param  = 0;
            sp.label  = a.label;
        }
    }
    // ⇨ THE SENDS VIEW'S OWN 5-8, and the reason this whole per-view block
    // exists. The sends/receives flip used to be a HIDDEN branch inside the
    // uf1_five_to_eight builtin: it fired only in the Sends view, sat in no
    // slot, showed in no editor, and could not be removed — so a user binding on
    // Shift+5-8 (Frank's preset browser) worked in three views and collided in
    // the fourth. Now the flip is a normal action in a normal slot: the Sends
    // view's own binding carries paging on Plain and the flip on Shift, which is
    // byte-for-byte what the hidden branch did, and both are movable.
    {
        auto& b = L1[ButtonId::Uf1FiveToEightSends];
        b.behavior = Behavior::Momentary;
        b.label    = "5-8";
        auto& sp = b.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Builtin;
        sp.action = "uf1_five_to_eight";
        auto& ss = b.shortPress[static_cast<int>(Modifier::Shift)];
        ss.type   = ActionType::Builtin;
        ss.action = "uf1_sends_receives_toggle";
        ss.label  = "RECEIVES";
    }
    // ⇨ AND THE PLUGIN VIEW'S 5-8 OPENS THE PRESET BROWSER on Shift.
    // The browser lists whatever the view resolves — in the channel views that
    // is the strip on the focused track — and in the Plugin view the four keys
    // under the display are all plug-in parameters, so it had nowhere to live
    // and shipped on no key at all. 5-8 does nothing at all in this view, so the
    // key is free, and Shift on it is free too. ONLY here: in DAW the key holds
    // the channel group, in Sends the paging and the receives flip, in Meter
    // SK4 already opens the browser (Frank 2026-09-03: "NUR AUF DEN VIEWS WO DER
    // SINN MACHT - ALSO PLUGIN, SONST GAR NIRGENDS").
    {
        auto& b = L1[ButtonId::Uf1FiveToEightPlugin];
        b.behavior = Behavior::Momentary;
        b.label    = "5-8";
        auto& sp = b.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Builtin;
        sp.action = "uf1_five_to_eight";
        auto& ss = b.shortPress[static_cast<int>(Modifier::Shift)];
        ss.type   = ActionType::Builtin;
        ss.action = "uf1_presets";
        ss.label  = "PRESETS";
    }
    // UF1 CHANNEL encoder ROTATION — the UF8's channel-encoder split, on the
    // UF1 (Frank 2026-09-03: "wieso ist shift+encoder = instance walk nicht in
    // den bindings?"). It was hardcoded in the drain since 2026-07-30; the
    // factory slots reproduce exactly what that code did, so nothing moves
    // until the user rebinds it.
    {
        auto& ce = L1[ButtonId::Uf1ChannelEncoder];
        ce.behavior = Behavior::Momentary;
        ce.label    = "Encoder";
        auto& spPlain = ce.shortPress[static_cast<int>(Modifier::Plain)];
        spPlain.type   = ActionType::Builtin;
        spPlain.action = "uf1_encoder_mode_dispatch";
        auto& spShift = ce.shortPress[static_cast<int>(Modifier::Shift)];
        spShift.type   = ActionType::Builtin;
        spShift.action = "instance_cycle";
    }
    // Key 2 PLAIN = Fine. Not a free choice: the UF1's firmware prints
    // "FINE CTRL 2" over this key with its own On/Off readout, and that caption
    // is not ours to change (it is drawn by the device, not sent). Anything else
    // bound here makes the display lie. It stays rebindable — but the factory
    // default has to be the one the hardware already promises.
    {
        Binding& bd = L1[ButtonId::Uf1SecKey2];
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Builtin;
        sp.action = "uf1_fine_toggle";
        sp.param  = 0;
        sp.label  = "FINE";
        bd.behavior = Behavior::Toggle;
    }
    // Key 1 PLAIN = REAPER's "Unsolo all tracks" (40340) — SSL's own factory
    // assignment for this key, and the one the display already assumes: the
    // SOLO CLR 1 caption sits over it and its SOLO ACTIVE indicator lights by
    // itself whenever anything is soloed. The key was unbound, so the lit
    // indicator pointed at a key that did nothing. Rebindable like every other.
    {
        auto& sp = L1[ButtonId::Uf1SecKey1].shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Reaper;
        sp.action = "40340";
        sp.param  = 0;
        sp.label  = "SOLO CLR";
    }
    // The remaining UF1 buttons (above-fader V-Pot push, display soft-keys,
    // channel soft-key, secondary transport, Scrub) ship UNBOUND — the user
    // assigns them in Settings → Bindings → UF1, matching how UF8 ships
    // Nav/Nudge unbound.

    // SEL DOUBLE-press factory default (UF1 SEL + shared UF8 SEL) →
    // `show_fx_chain`. Single-press select stays NATIVE on both surfaces;
    // this only makes the double-tap open the FX chain of the just-
    // selected track. Matches upgradeBackfillSelDouble_ (which fills the
    // same default into pre-v19 configs). Frank 2026-08-03.
    {
        auto seedSelDouble = [&](ButtonId id) {
            Binding& bd = L1[id];   // default-creates if missing
            bd.hasDoublePress = true;
            auto& dp  = bd.doublePress[static_cast<int>(Modifier::Plain)];
            dp.type   = ActionType::Builtin;
            dp.action = "show_fx_chain";
            dp.label  = "FX Chain";
        };
        seedSelDouble(ButtonId::Uf1Sel);
        seedSelDouble(ButtonId::Uf8Select);
    }
    // SEL LONG press (Frank 2026-09-30): assignable like any key, factory
    // default = strip_spill, which is what long SEL did hard-wired before
    // (folder spill in Folder Mode, VCA spill in VCA Mode). Same seed as
    // upgradeBackfillSelLong_.
    seedSelLong_(L1, ButtonId::Uf1Sel);
    seedSelLong_(L1, ButtonId::Uf8Select);
    // LAST, deliberately: it copies every base binding into the per-view and
    // per-jog-mode slots that have none of their own, so it has to run after
    // every base above is final — including the arrows' long press and the two
    // views that seed their own 5-8. See fillDerivedUf1Slots_.
    fillDerivedUf1Slots_(c);
    seedUf8LanesCross_(c);
    fillDerivedUf8EncSlots_(c);
    seedRmeSideCarBank_(c);
    seedRmeSideCarBankShift_(c);
    seedRmeSideCarBank23_(c);
}

// ---- JSON serialization ---------------------------------------------------

void appendEscaped(std::ostringstream& os, const std::string& s)
{
    os << '"';
    for (char c : s) {
        switch (c) {
            case '"':  os << "\\\""; break;
            case '\\': os << "\\\\"; break;
            case '\n': os << "\\n";  break;
            case '\r': os << "\\r";  break;
            case '\t': os << "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    os << buf;
                } else {
                    os << c;
                }
                break;
        }
    }
    os << '"';
}

// Write one layer's body — name, flags, vpot mode, bindings map. The
// `pad` strings are the indentation prefixes for the wrapping object's
// fields and the bindings map keys, so the same helper formats both
// the full-Config layer-array entry (4 / 8 spaces) and the standalone
// per-layer file (2 / 4 spaces).

const char* modifierKeyName_(int m)
{
    switch (m) {
        case static_cast<int>(Modifier::Plain): return "plain";
        case static_cast<int>(Modifier::Shift): return "shift";
        case static_cast<int>(Modifier::Cmd):   return "cmd";
        case static_cast<int>(Modifier::Ctrl):  return "ctrl";
    }
    return "plain";
}

int modifierFromKey_(const char* s)
{
    if (!s) return -1;
    if (std::strcmp(s, "plain") == 0) return static_cast<int>(Modifier::Plain);
    if (std::strcmp(s, "shift") == 0) return static_cast<int>(Modifier::Shift);
    if (std::strcmp(s, "cmd")   == 0) return static_cast<int>(Modifier::Cmd);
    if (std::strcmp(s, "ctrl")  == 0) return static_cast<int>(Modifier::Ctrl);
    return -1;
}

// A step counts as empty when it would fire nothing on dispatch:
// Reaper/Builtin/Keyboard with no action string are inert (the picker
// shows "Pick one" until the user selects something), Noop is always
// inert, MIDI carries its payload in numeric fields so it's never
// considered empty just from action being unset.
bool stepIsEmpty_(const ActionStep& st)
{
    switch (st.type) {
        case ActionType::Noop:     return true;
        case ActionType::Reaper:
        case ActionType::Builtin:
        case ActionType::Keyboard: return st.action.empty();
        case ActionType::Midi:     return false;
    }
    return true;
}

// ⚠ TWO QUESTIONS, TWO PREDICATES. Do not merge them again.
//   slotIsEmpty_   — "does this slot DO anything?" Used by DISPATCH:
//                    effectiveLongSlot_'s Plain fallback and the long/double
//                    arming sites. A slot carrying only a colour must count as
//                    empty here, or Shift+long-press stops firing and the arm
//                    swallows the press. Widening this broke exactly that.
//   slotHasNoData_ — "is there anything worth WRITING?" Used by the serialiser,
//                    which drops empty slots. A label-only slot is real data:
//                    that is what a soft-key's Shift set looks like, and what
//                    recallBankPreset writes into it (Frank 2026-08-18).
bool slotIsEmpty_(const ActionSlot& s)
{
    if (!stepIsEmpty_(s)) return false;
    for (const auto& st : s.extraSteps) {
        if (!stepIsEmpty_(st)) return false;
    }
    return true;
}

bool slotHasNoData_(const ActionSlot& s)
{
    if (!s.label.empty())                     return false;
    if (s.led.hasActive || s.led.hasInactive) return false;
    return slotIsEmpty_(s);
}

// The same question one level up: "is there anything worth WRITING about this
// whole key?" A soft-key carries more than its actions — a colour, a Behaviour,
// the LED-when-empty tick — and both soft-key stores decided emptiness from the
// ACTIONS alone. So the one case where those fields are the only thing the user
// set is exactly the case that dropped them: tick "LED when empty" on a key you
// deliberately left unassigned, restart, gone (Frank 2026-08-18). Belongs to the
// slotHasNoData_ family — it answers what to WRITE, never what DISPATCH should
// treat as empty. Do not hand it to a dispatch path.
bool bindingHasNoData_(const Binding& bd)
{
    if (!bd.label.empty())                    return false;
    if (bd.labelIsUserSet)                    return false;
    if (bd.behavior != Behavior::Momentary)   return false;
    if (bd.ledShowWhenEmpty)                  return false;
    if (bd.hasLongPress || bd.hasDoublePress) return false;
    // Factory LED appearance = white/Bright over white/Dim (struct defaults).
    if (bd.color[0] != 0xFF || bd.color[1] != 0xFF || bd.color[2] != 0xFF)
        return false;
    if (bd.brightness != Brightness::Bright)  return false;
    if (bd.inactiveColor[0] != 0xFF || bd.inactiveColor[1] != 0xFF
        || bd.inactiveColor[2] != 0xFF)
        return false;
    if (bd.inactiveBrightness != Brightness::Dim) return false;
    for (int m = 0; m < kModifierCount; ++m) {
        if (!slotHasNoData_(bd.shortPress[m]))  return false;
        if (!slotHasNoData_(bd.longPress[m]))   return false;
        if (!slotHasNoData_(bd.doublePress[m])) return false;
    }
    return true;
}

} // namespace

bool slotIsEmpty(const ActionSlot& s)
{
    return slotIsEmpty_(s);
}

namespace {

// Emit a single step's flat fields inline (no surrounding braces) —
// caller owns the wrapping object. Used by both the legacy single-step
// slot writer and the new step-array writer.
void serializeStepFields_(const ActionStep& s, std::ostringstream& os)
{
    os << "\"type\": ";   appendEscaped(os, actionTypeName(s.type));
    os << ", \"action\": "; appendEscaped(os, s.action);
    os << ", \"param\": " << s.param;
    // Only when not Main, so every file written before sections existed reads
    // and writes back byte for byte.
    if (s.section != kActionSectionMain) os << ", \"section\": " << s.section;
    if (!s.label.empty()) {
        os << ", \"label\": ";
        appendEscaped(os, s.label);
    }
    if (!s.textParam.empty()) {
        os << ", \"text\": ";
        appendEscaped(os, s.textParam);
    }
    // ⇨ KEEP THE MIDI FIELDS EVEN WHEN THE STEP IS NOT (CURRENTLY) MIDI.
    // The editor saves on every keystroke, so flipping a configured MIDI step to
    // REAPER for a moment wrote the step without its midi block and the device,
    // channel and data bytes were gone from disk — switching back gave you an
    // empty form (Frank 2026-08-18). Written whenever anything differs from the
    // struct defaults; a step that never was MIDI still writes nothing.
    const bool midiWorthKeeping =
        s.type == ActionType::Midi
     || !s.midiDevice.empty()
     || s.midiChannel != 1 || s.midiMsgType != 0
     || s.midiData1 != 60  || s.midiData2 != 127;
    if (midiWorthKeeping) {
        os << ", \"midi\": {";
        os << "\"device\": ";   appendEscaped(os, s.midiDevice);
        os << ", \"channel\": " << s.midiChannel;
        os << ", \"msg\": "     << s.midiMsgType;
        os << ", \"d1\": "      << s.midiData1;
        os << ", \"d2\": "      << s.midiData2;
        os << "}";
    }
    if (s.wait_ms > 0) {
        os << ", \"wait_ms\": " << s.wait_ms;
    }
    if (s.fireOnInactive) {
        os << ", \"fire_on_inactive\": true";
    }
    // Stepped-builtin fields (fx_param_inc / fx_param_dec). Only written
    // when non-default to keep the JSON tight for the common case.
    if (s.stepValue != 0.0f) {
        os << ", \"step_value\": " << s.stepValue;
    }
    if (s.wrap) {
        os << ", \"wrap\": true";
    }
}

bool slotHasLedOverride_(const ActionSlot& s)
{
    return s.led.hasActive || s.led.hasInactive;
}

void serializeLedOverride_(const LedOverride& lo, std::ostringstream& os)
{
    os << "{";
    bool first = true;
    if (lo.hasActive) {
        os << "\"color\": ["
           << int(lo.color[0]) << ", "
           << int(lo.color[1]) << ", "
           << int(lo.color[2]) << "]";
        os << ", \"brightness\": ";
        appendEscaped(os, brightnessName(lo.brightness));
        first = false;
    }
    if (lo.hasInactive) {
        if (!first) os << ", ";
        os << "\"inactive_color\": ["
           << int(lo.inactiveColor[0]) << ", "
           << int(lo.inactiveColor[1]) << ", "
           << int(lo.inactiveColor[2]) << "]";
        os << ", \"inactive_brightness\": ";
        appendEscaped(os, brightnessName(lo.inactiveBrightness));
    }
    os << "}";
}

// Emit a slot's body. Single-step slot with no LED override and no
// wait_ms collapses to the legacy flat shape (type/action/param/label/
// midi at the slot level). Anything richer emits {steps:[...], led:{}}.
void serializeSlotFields_(const ActionSlot& s, std::ostringstream& os)
{
    const bool useNew = !s.extraSteps.empty()
                     || s.wait_ms > 0
                     || s.repeat
                     || slotHasLedOverride_(s);
    if (!useNew) {
        serializeStepFields_(static_cast<const ActionStep&>(s), os);
        return;
    }
    os << "\"steps\": [";
    const int n = stepCount(s);
    for (int i = 0; i < n; ++i) {
        if (i) os << ", ";
        os << "{";
        serializeStepFields_(stepAt(s, i), os);
        os << "}";
    }
    os << "]";
    if (slotHasLedOverride_(s)) {
        os << ", \"led\": ";
        serializeLedOverride_(s.led, os);
    }
    if (s.repeat) {
        os << ", \"repeat\": true, \"repeat_ms\": " << int(s.repeatMs);
    }
}

// Emit the {plain, shift, cmd, ctrl} matrix object for one row of the
// short/long matrix. Slots with no action set are omitted to keep the
// JSON compact for the common case (most bindings only use plain).
void serializeMatrixRow_(const ActionSlot (&row)[kModifierCount],
                         std::ostringstream& os)
{
    os << "{";
    bool first = true;
    for (int m = 0; m < kModifierCount; ++m) {
        if (slotHasNoData_(row[m])) continue;
        if (!first) os << ", ";
        first = false;
        os << "\"" << modifierKeyName_(m) << "\": {";
        serializeSlotFields_(row[m], os);
        os << "}";
    }
    os << "}";
}

// Emit a Binding's body inline (no surrounding braces, no leading
// "name": prefix) — caller owns the wrapping object. Used by both the
// per-layer binding map and the user-bank slot serializers so the
// schema stays in one place.
void serializeBindingBody_(const Binding& bd, std::ostringstream& os)
{
    os << "\"behavior\": "; appendEscaped(os, behaviorName(bd.behavior));
    os << ", \"label\": ";  appendEscaped(os, bd.label);
    // Only emitted when true — an absent key reads as false, which is what a
    // factory-seeded label is.
    if (bd.labelIsUserSet) os << ", \"label_user\": true";
    os << ", \"color\": ["
       << int(bd.color[0]) << ", "
       << int(bd.color[1]) << ", "
       << int(bd.color[2]) << "]";
    os << ", \"brightness\": ";
    appendEscaped(os, brightnessName(bd.brightness));
    os << ", \"inactive_color\": ["
       << int(bd.inactiveColor[0]) << ", "
       << int(bd.inactiveColor[1]) << ", "
       << int(bd.inactiveColor[2]) << "]";
    os << ", \"inactive_brightness\": ";
    appendEscaped(os, brightnessName(bd.inactiveBrightness));
    if (bd.ledShowWhenEmpty) {
        os << ", \"led_show_when_empty\": true";
    }
    os << ", \"short\": ";
    serializeMatrixRow_(bd.shortPress, os);
    if (bd.hasLongPress) {
        os << ", \"long\": ";
        serializeMatrixRow_(bd.longPress, os);
    }
    if (bd.hasDoublePress) {
        os << ", \"double\": ";
        serializeMatrixRow_(bd.doublePress, os);
    }
}


// ---- MIDI CC layer (docs/midi-cc-layer-plan.md, Baustein C) ------------------
// "midi_cc": {"outputs": [...], "input": "", "follow_items": true,
//   "default_channel": 1, "pages": [ {"fader": [ctl x8], "vpot": [...],
//   "push": [...], "soft": [...], "send_plugin": [...], "foot": [ctl x2]} x5 ]}
// ctl: {"ch", "n", "hr", "beh", "name", "col"}. Additive keys, no version bump:
// an older Rea-Sixty skips them and reads the layer as a Reaper layer.
const char* const kCcKindKeys_[midicc::kKindCount] = {
    "fader", "vpot", "push", "soft", "send_plugin", "foot" };

void serializeCcLayer_(const midicc::Layer& L, std::ostringstream& os, const char* pad)
{
    os << "{\"outputs\": [";
    for (size_t i = 0; i < L.outputs.size(); ++i) {
        if (i) os << ", ";
        appendEscaped(os, L.outputs[i]);
    }
    os << "], \"input\": ";
    appendEscaped(os, L.inputDevice);
    os << ", \"follow_items\": " << (L.followItems ? "true" : "false")
       << ", \"default_channel\": " << L.defaultChannel << ", \"pages\": [";
    for (int p = 0; p < midicc::kPages; ++p) {
        if (p) os << ",";
        os << "\n" << pad << "  {";
        for (int k = 0; k < midicc::kKindCount; ++k) {
            const auto kind = static_cast<midicc::Kind>(k);
            if (k) os << ",";
            os << "\n" << pad << "    \"" << kCcKindKeys_[k] << "\": [";
            for (int i = 0; i < midicc::countOf(kind); ++i) {
                const midicc::Control& c = L.pages[p].at(kind, i);
                if (i) os << ", ";
                os << "{\"ch\": " << c.channel << ", \"n\": " << c.number
                   << ", \"hr\": " << (c.hiRes ? "true" : "false")
                   << ", \"beh\": \"" << (c.behaviour == midicc::Behaviour::Hold ? "hold" : "toggle")
                   << "\", \"name\": ";
                appendEscaped(os, c.name);
                os << ", \"col\": " << c.colour << "}";
            }
            os << "]";
        }
        os << "}";
    }
    os << "]}";
}

void serializeCcPresets_(const Config& c, std::ostringstream& os)
{
    if (c.ccPresets.empty()) return;
    os << ",\n  \"cc_presets\": [";
    for (size_t i = 0; i < c.ccPresets.size(); ++i) {
        if (i) os << ",";
        os << "\n    {\"name\": ";
        appendEscaped(os, c.ccPresets[i].name);
        os << ", \"layer\": ";
        serializeCcLayer_(c.ccPresets[i].layer, os, "    ");
        os << "}";
    }
    os << "\n  ]";
}

void serializeLayerBody_(const Layer& L, std::ostringstream& os,
                         const char* fieldPad, const char* bindingPad)
{
    os << fieldPad << "\"name\": ";
    appendEscaped(os, L.name);
    os << ",\n";
    os << fieldPad << "\"auto_when_mixer_visible\": "
       << (L.autoWhenMixerVisible ? "true" : "false") << ",\n";
    os << fieldPad << "\"vpot_default_mode\": ";
    appendEscaped(os, L.vpotDefaultMode);
    os << ",\n";
    if (L.kind == LayerKind::MidiCc)
        os << fieldPad << "\"kind\": \"midi_cc\",\n";
    if (L.kind == LayerKind::MidiCc || L.ccUsed) {
        os << fieldPad << "\"midi_cc\": ";
        serializeCcLayer_(L.cc, os, fieldPad);
        os << ",\n";
    }
    os << fieldPad << "\"bindings\": {";
    bool first = true;
    // ⇨ STABLE ORDER — walk kNames, not the map.
    // L.bindings is an unordered_map, so its iteration order shifts whenever the
    // map is rebuilt. Every load therefore rewrote the file with the same
    // bindings in a different order, and a config diff was mostly reshuffling
    // with any real change buried in it (Frank 2026-08-18, checking exactly that
    // after the v26 migration). kNames is the declaration order and already
    // serves as the stable order for findFirstBoundTo, for the same reason.
    // Nothing is lost by the switch: an entry without a name was skipped before
    // too, and a name is what kNames membership means.
    for (const auto& e : kNames) {
        if (!e.name || !*e.name) continue;
        const auto it = L.bindings.find(e.id);
        if (it == L.bindings.end()) continue;
        if (!first) os << ",";
        first = false;
        os << "\n" << bindingPad << "\"" << e.name << "\": {";
        serializeBindingBody_(it->second, os);
        os << "}";
    }
    if (!first) os << "\n" << fieldPad;
    os << "}\n";
}

// Emits all populated (layer, quick, subBank, slot) entries as a flat
// list. Empty slots are skipped so a default-constructed Config writes
// nothing here (no 432-line empty matrix in the JSON).
// onlyLayer >= 0 restricts the list to that layer and DROPS the "layer" field,
// so a per-layer export can be imported onto any layer. In that mode the array
// is emitted even when empty: absent means "this file says nothing about the
// soft-keys" (a pre-v2 layer file), empty means "this layer has none", and the
// importer has to be able to tell those apart.
void serializeUserQuicks_(const Config& c, std::ostringstream& os,
                          int onlyLayer = -1)
{
    // The local lambda that used to sit here asked slotIsEmpty_ — the DISPATCH
    // predicate — so a label-only or colour-only slot counted as empty and never
    // reached the file. bindingHasNoData_ is the writer's question.
    const int loLayer = (onlyLayer >= 0) ? onlyLayer : 0;
    const int hiLayer = (onlyLayer >= 0) ? onlyLayer + 1 : 3;

    bool anyData = false;
    for (int li = loLayer; li < hiLayer && !anyData; ++li) {
        for (int qi = 0; qi < kQuicksPerLayer && !anyData; ++qi) {
            for (int bi = 0; bi < kSubBanksPerQuick && !anyData; ++bi) {
                for (int si = 0; si < kSlotsPerSubBank && !anyData; ++si) {
                    if (!bindingHasNoData_(
                            c.userQuicks[li].quicks[qi].subBanks[bi].slots[si])) {
                        anyData = true;
                    }
                }
            }
        }
    }
    if (!anyData && onlyLayer < 0) return;

    os << ",\n  \"user_quicks\": [";
    bool first = true;
    for (int li = loLayer; li < hiLayer; ++li) {
        for (int qi = 0; qi < kQuicksPerLayer; ++qi) {
            for (int bi = 0; bi < kSubBanksPerQuick; ++bi) {
                for (int si = 0; si < kSlotsPerSubBank; ++si) {
                    const auto& bd = c.userQuicks[li].quicks[qi]
                                        .subBanks[bi].slots[si];
                    if (bindingHasNoData_(bd)) continue;
                    if (!first) os << ",";
                    first = false;
                    os << "\n    {";
                    if (onlyLayer < 0) os << "\"layer\": " << li << ", ";
                    os << "\"quick\": " << qi
                       << ", \"sub_bank\": " << bi
                       << ", \"slot\": " << si
                       << ", \"binding\": {";
                    serializeBindingBody_(bd, os);
                    os << "}}";
                }
            }
        }
    }
    os << "\n  ]";
}

// Per-(Layer, Quick) Sub-Bank LED overrides. Emitted as a flat list of
// entries — one per (L, Q, SB) with non-default appearance. Default
// is white/bright/dim, so an unmodified config writes nothing here.
void serializeSubBankLeds_(const Config& c, std::ostringstream& os,
                           int onlyLayer = -1)
{
    auto isDefault_ = [](const SubBankLed& a) {
        return a.color[0] == 255 && a.color[1] == 255 && a.color[2] == 255
            && a.brightness == Brightness::Bright
            && a.inactiveColor[0] == 255 && a.inactiveColor[1] == 255
            && a.inactiveColor[2] == 255
            && a.inactiveBrightness == Brightness::Dim;
    };

    const int loLayer = (onlyLayer >= 0) ? onlyLayer : 0;
    const int hiLayer = (onlyLayer >= 0) ? onlyLayer + 1 : 3;

    bool anyData = false;
    for (int li = loLayer; li < hiLayer && !anyData; ++li)
        for (int qi = 0; qi < kQuicksPerLayer && !anyData; ++qi)
            for (int bi = 0; bi < kSubBanksPerQuick && !anyData; ++bi)
                for (int m = 0; m < kSoftKeyModifierSets && !anyData; ++m)
                    if (!isDefault_(
                            c.userQuicks[li].quicks[qi].subBankLeds[bi][m]))
                        anyData = true;
    if (!anyData && onlyLayer < 0) return;

    os << ",\n  \"sub_bank_leds\": [";
    bool first = true;
    for (int li = loLayer; li < hiLayer; ++li) {
        for (int qi = 0; qi < kQuicksPerLayer; ++qi) {
            for (int bi = 0; bi < kSubBanksPerQuick; ++bi)
            for (int m = 0; m < kSoftKeyModifierSets; ++m) {
                const auto& a = c.userQuicks[li].quicks[qi].subBankLeds[bi][m];
                if (isDefault_(a)) continue;
                // A modifier set that inherits Plain has nothing of its own to
                // write; only a claimed one is real data.
                if (m != 0 && !a.isSet) continue;
                if (!first) os << ",";
                first = false;
                os << "\n    {";
                if (onlyLayer < 0) os << "\"layer\": " << li << ", ";
                os << "\"quick\": " << qi
                   << ", \"sub_bank\": " << bi
                   << ", \"mod\": " << m
                   << ", \"color\": [" << int(a.color[0]) << ", "
                                       << int(a.color[1]) << ", "
                                       << int(a.color[2]) << "]"
                   << ", \"brightness\": \"" << brightnessName(a.brightness) << "\""
                   << ", \"inactive_color\": [" << int(a.inactiveColor[0]) << ", "
                                                 << int(a.inactiveColor[1]) << ", "
                                                 << int(a.inactiveColor[2]) << "]"
                   << ", \"inactive_brightness\": \""
                   << brightnessName(a.inactiveBrightness) << "\""
                   << "}";
            }
        }
    }
    os << "\n  ]";
}

// Per-(Layer, Quick, Sub-Bank) dynamic-kind flags. Flat list, one entry
// per Sub-Bank whose kind != None. A dynamic Sub-Bank can have all-empty
// static slots (that's the point), so this can't piggy-back on the
// user_quicks slot list — it needs its own array. Default None writes
// nothing.
void serializeSubBankDynamic_(const Config& c, std::ostringstream& os,
                              int onlyLayer = -1)
{
    const int loLayer = (onlyLayer >= 0) ? onlyLayer : 0;
    const int hiLayer = (onlyLayer >= 0) ? onlyLayer + 1 : 3;

    bool anyData = false;
    for (int li = loLayer; li < hiLayer && !anyData; ++li)
        for (int qi = 0; qi < kQuicksPerLayer && !anyData; ++qi)
            for (int bi = 0; bi < kSubBanksPerQuick && !anyData; ++bi)
                for (int m = 0; m < kSoftKeyModifierSets && !anyData; ++m)
                    if (c.userQuicks[li].quicks[qi].subBanks[bi].dynamic[m]
                        != DynamicBankKind::None)
                        anyData = true;
    if (!anyData && onlyLayer < 0) return;

    os << ",\n  \"sub_bank_dynamic\": [";
    bool first = true;
    for (int li = loLayer; li < hiLayer; ++li)
        for (int qi = 0; qi < kQuicksPerLayer; ++qi)
            for (int bi = 0; bi < kSubBanksPerQuick; ++bi)
                for (int m = 0; m < kSoftKeyModifierSets; ++m) {
                    const auto k =
                        c.userQuicks[li].quicks[qi].subBanks[bi].dynamic[m];
                    if (k == DynamicBankKind::None) continue;
                    if (!first) os << ",";
                    first = false;
                    // "mod" absent means Plain, so a pre-v26 file reads back
                    // onto layer 0 exactly where it used to live.
                    os << "\n    {";
                    if (onlyLayer < 0) os << "\"layer\": " << li << ", ";
                    os << "\"quick\": " << qi
                       << ", \"sub_bank\": " << bi
                       << ", \"mod\": " << m
                       << ", \"kind\": " << static_cast<int>(k) << "}";
                }
    os << "\n  ]";
}

// Named Sub-Bank snapshots — flat list, each entry holds the preset's
// name + an array of 8 Binding bodies. Empty list writes nothing.
void serializeBankPresets_(const Config& c, std::ostringstream& os)
{
    if (c.bankPresets.empty()) return;
    os << ",\n  \"bank_presets\": [";
    bool first = true;
    for (const auto& p : c.bankPresets) {
        if (!first) os << ",";
        first = false;
        os << "\n    {\"name\": ";
        appendEscaped(os, p.name);
        os << ", \"slots\": [";
        for (int s = 0; s < kSlotsPerSubBank; ++s) {
            if (s) os << ",";
            os << "\n      {";
            serializeBindingBody_(p.slots[s], os);
            os << "}";
        }
        os << "\n    ]";
        // The Shift half, present only on a preset captured from a bank that
        // had one. Its absence IS hasShift=false on the way back in, so an
        // older file reads exactly as it did and needs no version bump.
        if (p.hasShift) {
            os << ", \"shift_slots\": [";
            for (int s = 0; s < kSlotsPerSubBank; ++s) {
                if (s) os << ",";
                os << "\n      {";
                serializeBindingBody_(p.shiftSlots[s], os);
                os << "}";
            }
            os << "\n    ]";
        }
        os << "}";
    }
    os << "\n  ]";
}

// Named UF1 bank snapshots. Same shape as bank_presets above, four slots
// instead of eight, and its own key so the two lists cannot be read into each
// other. Empty list writes nothing, so a config that has none is byte-identical
// to one from before this existed and needs no version bump.
void serializeUf1BankPresets_(const Config& c, std::ostringstream& os)
{
    if (c.uf1BankPresets.empty()) return;
    os << ",\n  \"uf1_bank_presets\": [";
    bool first = true;
    for (const auto& p : c.uf1BankPresets) {
        if (!first) os << ",";
        first = false;
        os << "\n    {\"name\": ";
        appendEscaped(os, p.name);
        os << ", \"slots\": [";
        for (int s = 0; s < kUf1SoftBankSlots; ++s) {
            if (s) os << ",";
            os << "\n      {";
            serializeBindingBody_(p.slots[s], os);
            os << "}";
        }
        os << "\n    ]";
        if (p.hasShift) {
            os << ", \"shift_slots\": [";
            for (int s = 0; s < kUf1SoftBankSlots; ++s) {
                if (s) os << ",";
                os << "\n      {";
                serializeBindingBody_(p.shiftSlots[s], os);
                os << "}";
            }
            os << "\n    ]";
        }
        os << "}";
    }
    os << "\n  ]";
}

// True when a UF1 soft-key bank slot carries nothing (all modifier
// short/long slots Noop + no label) — such slots are skipped on save.
static bool uf1BankSlotEmpty_(const Binding& bd)
{
    // A per-SET label counts, not just the key's own name: naming a UF1 soft-key
    // on the Shift set with no action assigned is a legitimate thing to do, and
    // this predicate dropping it is why that vanished on restart. It used to
    // spell out the slot loop itself and so missed the colour / Behaviour /
    // LED-when-empty fields the editor offers on an unassigned key; it now
    // shares the one writer predicate with the UF8 store.
    return bindingHasNoData_(bd);
}

// UF1 soft-key banks — flat list of {bank, slot, body}; only non-empty
// slots are written, so a virgin config stays clean.
void serializeUf1SoftBanks_(const Config& c, std::ostringstream& os)
{
    bool any = false;
    for (int b = 0; b < kUf1SoftBankStore && !any; ++b)
        for (int s = 0; s < kUf1SoftBankSlots; ++s)
            if (serializesUf1Bank_(b) && !uf1BankSlotEmpty_(c.uf1SoftBanks[b][s])) { any = true; break; }
    if (!any) return;
    os << ",\n  \"uf1_soft_banks\": [";
    bool first = true;
    for (int b = 0; b < kUf1SoftBankStore; ++b)
        for (int s = 0; s < kUf1SoftBankSlots; ++s) {
            const Binding& bd = c.uf1SoftBanks[b][s];
            if (!serializesUf1Bank_(b) || uf1BankSlotEmpty_(bd)) continue;
            if (!first) os << ",";
            first = false;
            os << "\n    {\"bank\": " << b << ", \"slot\": " << s
               << ", \"body\": {";
            serializeBindingBody_(bd, os);
            os << "}}";
        }
    os << "\n  ]";
}

// Per-bank UF1 dynamic-kind flags. Flat list, only non-None entries written
// (mirrors serializeSubBankDynamic_). Empty ⇒ nothing emitted.
void serializeUf1SoftBankDynamic_(const Config& c, std::ostringstream& os)
{
    bool any = false;
    for (int b = 0; b < kUf1SoftBankStore && !any; ++b)
        for (int m = 0; m < kSoftKeyModifierSets && !any; ++m)
            if (serializesUf1Bank_(b) && c.uf1SoftBankDynamic[b][m] != DynamicBankKind::None) any = true;
    if (!any) return;
    os << ",\n  \"uf1_soft_bank_dynamic\": [";
    bool first = true;
    for (int b = 0; b < kUf1SoftBankStore; ++b)
        for (int m = 0; m < kSoftKeyModifierSets; ++m) {
            const auto k = c.uf1SoftBankDynamic[b][m];
            if (!serializesUf1Bank_(b) || k == DynamicBankKind::None) continue;
            if (!first) os << ",";
            first = false;
            os << "\n    {\"bank\": " << b
               << ", \"mod\": " << m
               << ", \"kind\": " << static_cast<int>(k) << "}";
        }
    os << "\n  ]";
}

// Per-set user name, by set number. Flat list, only non-empty entries written.
void serializeSoftKeySetNames_(const Config& c, std::ostringstream& os)
{
    bool any = false;
    for (int n = 1; n <= kSoftKeySetCount && !any; ++n) {
        int l = 0, q = 0;
        if (softKeySetToLayerQuick(n, l, q) && !c.userQuicks[l].quicks[q].name.empty())
            any = true;
    }
    if (!any) return;
    os << ",\n  \"softkey_set_names\": [";
    bool first = true;
    for (int n = 1; n <= kSoftKeySetCount; ++n) {
        int l = 0, q = 0;
        if (!softKeySetToLayerQuick(n, l, q)) continue;
        const std::string& nm = c.userQuicks[l].quicks[q].name;
        if (nm.empty()) continue;
        if (!first) os << ",";
        first = false;
        os << "\n    {\"set\": " << n << ", \"name\": ";
        appendEscaped(os, nm);
        os << "}";
    }
    os << "\n  ]";
}

// Per-Sub-Bank UF8 user name. Flat list keyed by the bank's full address, only
// non-empty entries written, so a config that never names a bank is byte-identical
// to one from before v33.
void serializeUf8SubBankNames_(const Config& c, std::ostringstream& os)
{
    bool any = false;
    for (int l = 0; l < 3 && !any; ++l)
      for (int q = 0; q < kQuicksPerLayer && !any; ++q)
        for (int sb = 0; sb < kSubBanksPerQuick && !any; ++sb)
          for (int m = 0; m < kSoftKeyModifierSets && !any; ++m)
            if (!c.userQuicks[l].quicks[q].subBanks[sb].name[m].empty()) any = true;
    if (!any) return;
    os << ",\n  \"uf8_sub_bank_names\": [";
    bool first = true;
    for (int l = 0; l < 3; ++l)
      for (int q = 0; q < kQuicksPerLayer; ++q)
        for (int sb = 0; sb < kSubBanksPerQuick; ++sb)
          for (int m = 0; m < kSoftKeyModifierSets; ++m) {
            const std::string& nm = c.userQuicks[l].quicks[q].subBanks[sb].name[m];
            if (nm.empty()) continue;
            if (!first) os << ",";
            first = false;
            os << "\n    {\"layer\": " << l << ", \"quick\": " << q
               << ", \"sub\": " << sb << ", \"mod\": " << m << ", \"name\": ";
            appendEscaped(os, nm);
            os << "}";
          }
    os << "\n  ]";
}

// Per-bank UF1 user name. Flat list, only non-empty entries written, same shape
// as the dynamic-kind list above. Empty ⇒ nothing emitted, so a config that never
// names a bank is byte-identical to one from before v32.
void serializeUf1SoftBankNames_(const Config& c, std::ostringstream& os)
{
    bool any = false;
    for (int b = 0; b < kUf1SoftBankStore && !any; ++b)
        for (int m = 0; m < kSoftKeyModifierSets && !any; ++m)
            if (serializesUf1Bank_(b) && !c.uf1SoftBankName[b][m].empty()) any = true;
    if (!any) return;
    os << ",\n  \"uf1_soft_bank_names\": [";
    bool first = true;
    for (int b = 0; b < kUf1SoftBankStore; ++b)
        for (int m = 0; m < kSoftKeyModifierSets; ++m) {
            if (!serializesUf1Bank_(b) || c.uf1SoftBankName[b][m].empty()) continue;
            if (!first) os << ",";
            first = false;
            os << "\n    {\"bank\": " << b << ", \"mod\": " << m << ", \"name\": ";
            appendEscaped(os, c.uf1SoftBankName[b][m]);
            os << "}";
        }
    os << "\n  ]";
}

// The UF8 lamps of the RME banks (Config::rmeBankLed). Only banks off the
// factory (white, bright / dim) are written, and only by the program that owns
// the RME banks (serializesUf1Bank_), so Rea-Sixty's file stays without them.
bool rmeBankLedIsFactory_(const SubBankLed& a)
{
    const SubBankLed f{};
    return std::equal(std::begin(a.color), std::end(a.color), std::begin(f.color))
        && std::equal(std::begin(a.inactiveColor), std::end(a.inactiveColor), std::begin(f.inactiveColor))
        && a.brightness == f.brightness && a.inactiveBrightness == f.inactiveBrightness;
}

void serializeRmeBankLeds_(const Config& c, std::ostringstream& os)
{
    bool any = false;
    for (int r = 0; r < kUf1RmeBankCount && !any; ++r)
        if (serializesUf1Bank_(kUf1RmeBankBase + r) && !rmeBankLedIsFactory_(c.rmeBankLed[r])) any = true;
    if (!any) return;
    os << ",\n  \"rme_bank_leds\": [";
    bool first = true;
    for (int r = 0; r < kUf1RmeBankCount; ++r) {
        const SubBankLed& a = c.rmeBankLed[r];
        if (!serializesUf1Bank_(kUf1RmeBankBase + r) || rmeBankLedIsFactory_(a)) continue;
        if (!first) os << ",";
        first = false;
        os << "\n    {\"bank\": " << r
           << ", \"color\": [" << int(a.color[0]) << ", " << int(a.color[1]) << ", " << int(a.color[2]) << "]"
           << ", \"brightness\": \"" << brightnessName(a.brightness) << "\""
           << ", \"inactive_color\": [" << int(a.inactiveColor[0]) << ", " << int(a.inactiveColor[1])
           << ", " << int(a.inactiveColor[2]) << "]"
           << ", \"inactive_brightness\": \"" << brightnessName(a.inactiveBrightness) << "\"}";
    }
    os << "\n  ]";
}

// The UF1's own jog modes (v58). Only slots that differ from a fresh one are
// written, so a config that never touches them stays byte-identical.
void serializeUf1JogUser_(const Config& c, std::ostringstream& os)
{
    const Uf1JogUserMode fresh{};
    bool any = false;
    for (int i = 0; i < kUf1JogUserModes; ++i) if (!(c.uf1JogUser[i] == fresh)) any = true;
    if (!any) return;
    os << ",\n  \"uf1_jog_user\": [";
    bool first = true;
    for (int i = 0; i < kUf1JogUserModes; ++i) {
        const Uf1JogUserMode& m = c.uf1JogUser[i];
        if (m == fresh) continue;
        if (!first) os << ",";
        first = false;
        os << "\n    {\"slot\": " << i << ", \"name\": ";
        appendEscaped(os, m.name);
        os << ", \"relative\": " << (m.relative ? "true" : "false")
           << ", \"divider\": " << m.divider << "}";
    }
    os << "\n  ]";
}

std::string serialize(const Config& c)
{
    std::ostringstream os;
    os << "{\n";
    os << "  \"version\": " << c.version << ",\n";
    os << "  \"active_layer\": " << c.activeLayer << ",\n";
    os << "  \"layers\": [\n";
    for (int i = 0; i < 3; ++i) {
        os << "    {\n";
        serializeLayerBody_(c.layers[i], os, "      ", "        ");
        os << "    }" << (i < 2 ? "," : "") << "\n";
    }
    os << "  ]";
    serializeUserQuicks_(c, os);
    serializeSubBankLeds_(c, os);
    serializeSubBankDynamic_(c, os);
    serializeBankPresets_(c, os);
    serializeUf1BankPresets_(c, os);
    serializeUf1SoftBanks_(c, os);
    serializeUf1SoftBankDynamic_(c, os);
    serializeSoftKeySetNames_(c, os);
    serializeUf8SubBankNames_(c, os);
    serializeUf1SoftBankNames_(c, os);
    serializeRmeBankLeds_(c, os);
    serializeUf1JogUser_(c, os);
    serializeCcPresets_(c, os);
    os << "\n}\n";
    return os.str();
}

// Standalone per-layer envelope. The "type" / "index" fields let
// importLayerFrom verify the file before applying it (and let users
// recognise the file at a glance).
std::string serializeOneLayer_(const Config& c, int idx)
{
    std::ostringstream os;
    os << "{\n";
    // v2 carries the layer's 144 top-soft-key slots as well. v1 files only ever
    // held the layer's button map, so "save layer" handed back a file that
    // silently rebuilt half the layer on import — with a success message
    // (Frank 2026-08-18). The three arrays below are layer-relative (no "layer"
    // field), so a layer saved from L1 can be loaded onto L3.
    os << "  \"version\": 2,\n";
    os << "  \"type\": \"layer\",\n";
    os << "  \"index\": " << idx << ",\n";
    os << "  \"layer\": {\n";
    serializeLayerBody_(c.layers[idx], os, "    ", "      ");
    os << "  }";
    serializeUserQuicks_(c, os, idx);
    serializeSubBankLeds_(c, os, idx);
    serializeSubBankDynamic_(c, os, idx);
    os << "\n}\n";
    return os.str();
}

// Read a single ActionStep's fields from a JSON object.
bool parseStepFields_(wdl_json_element* obj, ActionStep& out)
{
    if (!obj || !obj->is_object()) return false;
    if (auto* v = obj->get_item_by_name("type"))
        out.type = actionTypeFromName(v->get_string_value());
    if (auto* v = obj->get_item_by_name("action"))
        if (auto* s = v->get_string_value()) out.action = s;
    if (auto* v = obj->get_item_by_name("param"))
        if (auto* s = v->get_string_value(true)) out.param = std::atoi(s);
    // An unknown section would send the number to a section that cannot run
    // it; Main is what such a step was before.
    if (auto* v = obj->get_item_by_name("section"))
        if (auto* s = v->get_string_value(true)) {
            const int sec = std::atoi(s);
            out.section = actionSectionKnown(sec) ? sec : kActionSectionMain;
        }
    if (auto* v = obj->get_item_by_name("label"))
        if (auto* s = v->get_string_value()) out.label = s;
    if (auto* v = obj->get_item_by_name("text"))
        if (auto* s = v->get_string_value()) out.textParam = s;
    if (auto* v = obj->get_item_by_name("wait_ms"))
        if (auto* s = v->get_string_value(true)) out.wait_ms = std::atoi(s);
    if (auto* v = obj->get_item_by_name("fire_on_inactive"))
        if (auto* s = v->get_string_value(true))
            out.fireOnInactive = (std::atoi(s) != 0);
    if (auto* v = obj->get_item_by_name("step_value"))
        if (auto* s = v->get_string_value(true))
            out.stepValue = static_cast<float>(std::atof(s));
    if (auto* v = obj->get_item_by_name("wrap"))
        if (auto* s = v->get_string_value(true))
            out.wrap = (std::atoi(s) != 0);
    if (auto* mi = obj->get_item_by_name("midi"); mi && mi->is_object()) {
        if (auto* v = mi->get_item_by_name("device"))
            if (auto* s = v->get_string_value()) out.midiDevice = s;
        if (auto* v = mi->get_item_by_name("channel"))
            if (auto* s = v->get_string_value(true)) out.midiChannel = std::atoi(s);
        if (auto* v = mi->get_item_by_name("msg"))
            if (auto* s = v->get_string_value(true)) out.midiMsgType = std::atoi(s);
        if (auto* v = mi->get_item_by_name("d1"))
            if (auto* s = v->get_string_value(true)) out.midiData1 = std::atoi(s);
        if (auto* v = mi->get_item_by_name("d2"))
            if (auto* s = v->get_string_value(true)) out.midiData2 = std::atoi(s);
    }
    return true;
}

void parseLedOverride_(wdl_json_element* obj, LedOverride& out)
{
    if (!obj || !obj->is_object()) return;
    if (auto* v = obj->get_item_by_name("color"); v && v->is_array()) {
        for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
            if (auto* s = v->enum_item(k)->get_string_value(true)) {
                int x = std::atoi(s);
                if (x < 0) x = 0; else if (x > 255) x = 255;
                out.color[k] = static_cast<uint8_t>(x);
            }
        }
        out.hasActive = true;
    }
    if (auto* v = obj->get_item_by_name("brightness")) {
        out.brightness = brightnessFromName(v->get_string_value());
        out.hasActive = true;
    }
    if (auto* v = obj->get_item_by_name("inactive_color"); v && v->is_array()) {
        for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
            if (auto* s = v->enum_item(k)->get_string_value(true)) {
                int x = std::atoi(s);
                if (x < 0) x = 0; else if (x > 255) x = 255;
                out.inactiveColor[k] = static_cast<uint8_t>(x);
            }
        }
        out.hasInactive = true;
    }
    if (auto* v = obj->get_item_by_name("inactive_brightness")) {
        out.inactiveBrightness = brightnessFromName(v->get_string_value());
        out.hasInactive = true;
    }
}

// Read a single ActionSlot's fields. Accepts both legacy single-action
// shape (type/action/param/label/midi at the slot level) and the new
// {steps:[...], led:{}} shape. Missing keys leave defaults intact.
bool parseSlotFields_(wdl_json_element* obj, ActionSlot& out)
{
    if (!obj || !obj->is_object()) return false;
    if (auto* steps = obj->get_item_by_name("steps");
        steps && steps->is_array() && steps->m_array) {
        const int n = steps->m_array->GetSize();
        for (int i = 0; i < n; ++i) {
            if (i == 0) {
                parseStepFields_(steps->enum_item(0),
                                 static_cast<ActionStep&>(out));
            } else {
                ActionStep st;
                parseStepFields_(steps->enum_item(i), st);
                out.extraSteps.push_back(std::move(st));
            }
        }
    } else {
        parseStepFields_(obj, static_cast<ActionStep&>(out));
    }
    if (auto* led = obj->get_item_by_name("led"); led && led->is_object()) {
        parseLedOverride_(led, out.led);
    }
    if (auto* r = obj->get_item_by_name("repeat")) {
        const char* v = r->get_string_value(true);
        out.repeat = v && (std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0);
    }
    if (auto* ms = obj->get_item_by_name("repeat_ms")) {
        if (const char* v = ms->get_string_value(true)) {
            out.repeatMs = static_cast<std::uint16_t>(
                std::clamp(std::atoi(v), kRepeatMsMin, kRepeatMsMax));
        }
    }
    return true;
}

// Read a {plain, shift, cmd, ctrl} matrix-row object into the 4-element
// slot array. Missing modifier keys leave their slot at default (Noop).
void parseMatrixRow_(wdl_json_element* obj, ActionSlot (&row)[kModifierCount])
{
    if (!obj || !obj->is_object()) return;
    const int n = obj->m_array ? obj->m_array->GetSize() : 0;
    for (int i = 0; i < n; ++i) {
        const char* key = obj->enum_item_name(i);
        wdl_json_element* it = obj->enum_item(i);
        const int m = modifierFromKey_(key);
        if (m < 0) continue;
        parseSlotFields_(it, row[m]);
    }
}

// ⛔ The plain, single-step, short-press slot has NO per-slot LED override. The
// binding-level Active/Inactive colour IS its colour, and the editor has not
// offered an override there since 2026-06-22 (Stream C1, deliberately: it was
// redundant and confusing). But the READ path never learned that —
// effectiveLedActive still lets slot.led win over bd.color — so a stored
// override there is unreachable AND in force at the same time: the key wears a
// colour that no screen shows and no button clears.
//
// Frank 2026-09-18, send/plugin 8: he set green on the SHIFT override, plain
// carried green too, the editor showed white at the bottom, and there was
// nowhere to go. Left behind by a push-cycle that later collapsed back to one
// step, when the override section was still on screen.
//
// Dropped on load, so a leftover cannot outlive the UI that made it. Long-press
// and the modifier slots keep theirs — the editor shows those.
void dropUnreachablePlainLed_(Binding& bd)
{
    auto& p = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (p.extraSteps.empty()) p.led = LedOverride{};
}

// ⇨ A MODIFIER'S PRESS / TOGGLE IS ITS PARAM (Frank 2026-09-28). Until then the
// editor showed two menus for it, Behavior and Mode, and only Mode did
// anything: Behavior Toggle with Mode Momentary held the modifier. The param
// is what the handler has always read, so it wins, and the behaviour is set to
// say the same thing. Nothing a key does changes. Called last, after every
// migration of an older file.
void alignModifierBehavior_(Binding& bd)
{
    const auto& p = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (p.type != ActionType::Builtin || !isModifierBuiltin(p.action)) return;
    bd.behavior = (p.param == 1) ? Behavior::Toggle : Behavior::Hold;
}

// Parse a Binding from its JSON object (new-schema only — no
// type/action/param/midi/long_press fallback). Used by parseUserQuicks_.
// parseLayer_ has its own inline logic that also covers the old
// pre-matrix schema, so it doesn't go through this helper.
void parseBindingBody_(wdl_json_element* be, Binding& bd)
{
    if (!be || !be->is_object()) return;
    if (auto* v = be->get_item_by_name("behavior"))
        bd.behavior = behaviorFromName(v->get_string_value());
    if (auto* v = be->get_item_by_name("label"))
        if (auto* s = v->get_string_value()) bd.label = s;
    if (auto* v = be->get_item_by_name("color"); v && v->is_array()) {
        for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
            if (auto* s = v->enum_item(k)->get_string_value(true)) {
                int x = std::atoi(s);
                if (x < 0) x = 0; else if (x > 255) x = 255;
                bd.color[k] = static_cast<uint8_t>(x);
            }
        }
    }
    if (auto* v = be->get_item_by_name("brightness"))
        bd.brightness = brightnessFromName(v->get_string_value());
    if (auto* v = be->get_item_by_name("inactive_color"); v && v->is_array()) {
        for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
            if (auto* s = v->enum_item(k)->get_string_value(true)) {
                int x = std::atoi(s);
                if (x < 0) x = 0; else if (x > 255) x = 255;
                bd.inactiveColor[k] = static_cast<uint8_t>(x);
            }
        }
    } else {
        bd.inactiveColor[0] = bd.color[0];
        bd.inactiveColor[1] = bd.color[1];
        bd.inactiveColor[2] = bd.color[2];
    }
    if (auto* v = be->get_item_by_name("inactive_brightness"))
        bd.inactiveBrightness = brightnessFromName(v->get_string_value());
    if (auto* v = be->get_item_by_name("led_show_when_empty"))
        if (auto* s = v->get_string_value(true))
            bd.ledShowWhenEmpty = (std::strcmp(s, "true") == 0
                                || std::strcmp(s, "1") == 0);
    if (auto* v = be->get_item_by_name("label_user"))
        if (auto* s = v->get_string_value(true))
            bd.labelIsUserSet = (std::strcmp(s, "true") == 0
                              || std::strcmp(s, "1") == 0);
    if (auto* v = be->get_item_by_name("short"))
        parseMatrixRow_(v, bd.shortPress);
    dropUnreachablePlainLed_(bd);
    if (auto* v = be->get_item_by_name("long"); v && v->is_object()) {
        bd.hasLongPress = true;
        parseMatrixRow_(v, bd.longPress);
    }
    if (auto* v = be->get_item_by_name("double"); v && v->is_object()) {
        bd.hasDoublePress = true;
        parseMatrixRow_(v, bd.doublePress);
    }
    alignModifierBehavior_(bd);
}

// forceLayer >= 0 ignores each entry's "layer" field (a per-layer export
// omits it) and writes everything onto that layer instead.
void parseUserQuicks_(wdl_json_element* root, Config& out, int forceLayer = -1)
{
    auto* arr = root->get_item_by_name("user_quicks");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int layer = forceLayer, quick = -1, subBank = -1, slot = -1;
        if (forceLayer < 0)
            if (auto* v = eo->get_item_by_name("layer"))
                if (auto* s = v->get_string_value(true)) layer = std::atoi(s);
        if (auto* v = eo->get_item_by_name("quick"))
            if (auto* s = v->get_string_value(true)) quick = std::atoi(s);
        if (auto* v = eo->get_item_by_name("sub_bank"))
            if (auto* s = v->get_string_value(true)) subBank = std::atoi(s);
        if (auto* v = eo->get_item_by_name("slot"))
            if (auto* s = v->get_string_value(true)) slot = std::atoi(s);
        if (layer   < 0 || layer   >= 3)                 continue;
        if (quick   < 0 || quick   >= kQuicksPerLayer)   continue;
        if (subBank < 0 || subBank >= kSubBanksPerQuick) continue;
        if (slot    < 0 || slot    >= kSlotsPerSubBank)  continue;
        auto* bodyObj = eo->get_item_by_name("binding");
        if (!bodyObj || !bodyObj->is_object()) continue;
        Binding& bd = out.userQuicks[layer].quicks[quick]
                          .subBanks[subBank].slots[slot];
        bd = Binding{};
        parseBindingBody_(bodyObj, bd);
    }
}

// forceLayer >= 0 ignores each entry's "layer" field (a per-layer export
// omits it) and writes everything onto that layer instead.
void parseSubBankLeds_(wdl_json_element* root, Config& out, int forceLayer = -1)
{
    auto* arr = root->get_item_by_name("sub_bank_leds");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int layer = forceLayer, quick = -1, subBank = -1;
        if (forceLayer < 0)
            if (auto* v = eo->get_item_by_name("layer"))
                if (auto* s = v->get_string_value(true)) layer = std::atoi(s);
        if (auto* v = eo->get_item_by_name("quick"))
            if (auto* s = v->get_string_value(true)) quick = std::atoi(s);
        if (auto* v = eo->get_item_by_name("sub_bank"))
            if (auto* s = v->get_string_value(true)) subBank = std::atoi(s);
        if (layer   < 0 || layer   >= 3)                 continue;
        if (quick   < 0 || quick   >= kQuicksPerLayer)   continue;
        if (subBank < 0 || subBank >= kSubBanksPerQuick) continue;
        int mod = 0;   // absent = Plain (pre-v27 shape)
        if (auto* v = eo->get_item_by_name("mod"))
            if (auto* t = v->get_string_value(true)) mod = std::atoi(t);
        if (mod < 0 || mod >= kSoftKeyModifierSets) continue;
        SubBankLed& a = out.userQuicks[layer].quicks[quick]
                            .subBankLeds[subBank][mod];
        a = SubBankLed{};
        a.isSet = (mod != 0);
        if (auto* v = eo->get_item_by_name("color"); v && v->is_array()) {
            for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
                if (auto* s = v->enum_item(k)->get_string_value(true)) {
                    int x = std::atoi(s);
                    if (x < 0) x = 0; else if (x > 255) x = 255;
                    a.color[k] = static_cast<uint8_t>(x);
                }
            }
        }
        if (auto* v = eo->get_item_by_name("brightness"))
            a.brightness = brightnessFromName(v->get_string_value());
        if (auto* v = eo->get_item_by_name("inactive_color");
            v && v->is_array()) {
            for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
                if (auto* s = v->enum_item(k)->get_string_value(true)) {
                    int x = std::atoi(s);
                    if (x < 0) x = 0; else if (x > 255) x = 255;
                    a.inactiveColor[k] = static_cast<uint8_t>(x);
                }
            }
        }
        if (auto* v = eo->get_item_by_name("inactive_brightness"))
            a.inactiveBrightness = brightnessFromName(v->get_string_value());
    }
}

// forceLayer >= 0 ignores each entry's "layer" field (a per-layer export
// omits it) and writes everything onto that layer instead.
void parseSubBankDynamic_(wdl_json_element* root, Config& out, int forceLayer = -1)
{
    auto* arr = root->get_item_by_name("sub_bank_dynamic");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int layer = forceLayer, quick = -1, subBank = -1, kind = 0;
        if (forceLayer < 0)
            if (auto* v = eo->get_item_by_name("layer"))
                if (auto* s = v->get_string_value(true)) layer = std::atoi(s);
        if (auto* v = eo->get_item_by_name("quick"))
            if (auto* s = v->get_string_value(true)) quick = std::atoi(s);
        if (auto* v = eo->get_item_by_name("sub_bank"))
            if (auto* s = v->get_string_value(true)) subBank = std::atoi(s);
        if (auto* v = eo->get_item_by_name("kind"))
            if (auto* s = v->get_string_value(true)) kind = std::atoi(s);
        if (layer   < 0 || layer   >= 3)                 continue;
        if (quick   < 0 || quick   >= kQuicksPerLayer)   continue;
        if (subBank < 0 || subBank >= kSubBanksPerQuick) continue;
        if (kind < 0 || kind > static_cast<int>(kDynamicBankKindLast))
            continue;
        int mod = 0;   // absent = Plain (pre-v26 shape)
        if (auto* v = eo->get_item_by_name("mod"))
            if (auto* t = v->get_string_value(true)) mod = std::atoi(t);
        if (mod < 0 || mod >= kSoftKeyModifierSets) continue;
        out.userQuicks[layer].quicks[quick].subBanks[subBank].dynamic[mod] =
            static_cast<DynamicBankKind>(kind);
    }
}

void parseBankPresets_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("bank_presets");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        SoftKeyBankPreset p;
        if (auto* v = eo->get_item_by_name("name"))
            if (auto* s = v->get_string_value()) p.name = s;
        if (p.name.empty()) continue;     // skip nameless garbage
        auto* slots = eo->get_item_by_name("slots");
        if (slots && slots->is_array() && slots->m_array) {
            const int sn = slots->m_array->GetSize();
            for (int s = 0; s < sn && s < kSlotsPerSubBank; ++s) {
                wdl_json_element* sl = slots->enum_item(s);
                if (sl && sl->is_object()) {
                    parseBindingBody_(sl, p.slots[s]);
                }
            }
        }
        auto* shift = eo->get_item_by_name("shift_slots");
        if (shift && shift->is_array() && shift->m_array) {
            const int sn = shift->m_array->GetSize();
            for (int s = 0; s < sn && s < kSlotsPerSubBank; ++s) {
                wdl_json_element* sl = shift->enum_item(s);
                if (sl && sl->is_object()) {
                    parseBindingBody_(sl, p.shiftSlots[s]);
                    p.hasShift = true;
                }
            }
        }
        out.bankPresets.push_back(std::move(p));
    }
}

void parseUf1BankPresets_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("uf1_bank_presets");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        Uf1BankPreset p;
        if (auto* v = eo->get_item_by_name("name"))
            if (auto* str = v->get_string_value()) p.name = str;
        if (p.name.empty()) continue;     // skip nameless garbage
        auto* slots = eo->get_item_by_name("slots");
        if (slots && slots->is_array() && slots->m_array) {
            const int sn = slots->m_array->GetSize();
            for (int s = 0; s < sn && s < kUf1SoftBankSlots; ++s) {
                wdl_json_element* sl = slots->enum_item(s);
                if (sl && sl->is_object()) parseBindingBody_(sl, p.slots[s]);
            }
        }
        auto* shift = eo->get_item_by_name("shift_slots");
        if (shift && shift->is_array() && shift->m_array) {
            const int sn = shift->m_array->GetSize();
            for (int s = 0; s < sn && s < kUf1SoftBankSlots; ++s) {
                wdl_json_element* sl = shift->enum_item(s);
                if (sl && sl->is_object()) {
                    parseBindingBody_(sl, p.shiftSlots[s]);
                    p.hasShift = true;
                }
            }
        }
        out.uf1BankPresets.push_back(std::move(p));
    }
}

void parseUf1SoftBanks_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("uf1_soft_banks");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int bank = -1, slot = -1;
        if (auto* v = eo->get_item_by_name("bank"))
            if (auto* s = v->get_string_value(true)) bank = std::atoi(s);
        if (auto* v = eo->get_item_by_name("slot"))
            if (auto* s = v->get_string_value(true)) slot = std::atoi(s);
        if (bank < 0 || bank >= kUf1SoftBankStore) continue;
        if (slot < 0 || slot >= kUf1SoftBankSlots) continue;
        auto* bodyObj = eo->get_item_by_name("body");
        if (!bodyObj || !bodyObj->is_object()) continue;
        Binding& bd = out.uf1SoftBanks[bank][slot];
        bd = Binding{};
        parseBindingBody_(bodyObj, bd);
    }
}

void parseUf1SoftBankDynamic_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("uf1_soft_bank_dynamic");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int bank = -1, kind = 0;
        if (auto* v = eo->get_item_by_name("bank"))
            if (auto* s = v->get_string_value(true)) bank = std::atoi(s);
        if (auto* v = eo->get_item_by_name("kind"))
            if (auto* s = v->get_string_value(true)) kind = std::atoi(s);
        if (bank < 0 || bank >= kUf1SoftBankStore) continue;
        if (kind < 0 || kind > static_cast<int>(kDynamicBankKindLast))
            continue;
        int mod = 0;   // absent = Plain (pre-v26 shape)
        if (auto* v = eo->get_item_by_name("mod"))
            if (auto* t = v->get_string_value(true)) mod = std::atoi(t);
        if (mod < 0 || mod >= kSoftKeyModifierSets) continue;
        out.uf1SoftBankDynamic[bank][mod] = static_cast<DynamicBankKind>(kind);
    }
}

void parseSoftKeySetNames_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("softkey_set_names");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int setNo = -1;
        if (auto* v = eo->get_item_by_name("set"))
            if (auto* t = v->get_string_value(true)) setNo = std::atoi(t);
        int l = 0, q = 0;
        if (!softKeySetToLayerQuick(setNo, l, q)) continue;
        if (auto* v = eo->get_item_by_name("name"))
            if (auto* t = v->get_string_value(true))
                out.userQuicks[l].quicks[q].name = t;
    }
}

void parseUf8SubBankNames_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("uf8_sub_bank_names");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int layer = -1, quick = -1, sub = -1, mod = 0;
        auto num = [&](const char* key, int& dst) {
            if (auto* v = eo->get_item_by_name(key))
                if (auto* t = v->get_string_value(true)) dst = std::atoi(t);
        };
        num("layer", layer); num("quick", quick); num("sub", sub); num("mod", mod);
        if (layer < 0 || layer >= 3) continue;
        if (quick < 0 || quick >= kQuicksPerLayer) continue;
        if (sub   < 0 || sub   >= kSubBanksPerQuick) continue;
        if (mod   < 0 || mod   >= kSoftKeyModifierSets) continue;
        if (auto* v = eo->get_item_by_name("name"))
            if (auto* t = v->get_string_value(true))
                out.userQuicks[layer].quicks[quick].subBanks[sub].name[mod] = t;
    }
}

void parseUf1JogUser_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("uf1_jog_user");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int slot = -1;
        if (auto* v = eo->get_item_by_name("slot"))
            if (auto* t = v->get_string_value(true)) slot = std::atoi(t);
        if (slot < 0 || slot >= kUf1JogUserModes) continue;
        Uf1JogUserMode& m = out.uf1JogUser[slot];
        if (auto* v = eo->get_item_by_name("name"))
            if (auto* t = v->get_string_value(true))
                m.name = std::string(t).substr(0, kUf1JogUserNameMax);
        if (auto* v = eo->get_item_by_name("relative"))
            if (auto* t = v->get_string_value(true))
                m.relative = std::strcmp(t, "true") == 0 || std::atoi(t) != 0;
        if (auto* v = eo->get_item_by_name("divider"))
            if (auto* t = v->get_string_value(true))
                m.divider = std::clamp(std::atoi(t), 1, kUf1JogUserDividerMax);
    }
}

void parseUf1SoftBankNames_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("uf1_soft_bank_names");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int bank = -1, mod = 0;
        if (auto* v = eo->get_item_by_name("bank"))
            if (auto* t = v->get_string_value(true)) bank = std::atoi(t);
        if (auto* v = eo->get_item_by_name("mod"))
            if (auto* t = v->get_string_value(true)) mod = std::atoi(t);
        if (bank < 0 || bank >= kUf1SoftBankStore) continue;
        if (mod  < 0 || mod  >= kSoftKeyModifierSets) continue;
        if (auto* v = eo->get_item_by_name("name"))
            if (auto* t = v->get_string_value(true))
                out.uf1SoftBankName[bank][mod] = t;
    }
}

void parseRmeBankLeds_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("rme_bank_leds");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    auto rgb = [](wdl_json_element* v, uint8_t (&dst)[3]) {
        if (!v || !v->is_array() || !v->m_array) return;
        for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k)
            if (auto* s = v->enum_item(k)->get_string_value(true))
                dst[k] = static_cast<uint8_t>(std::clamp(std::atoi(s), 0, 255));
    };
    const int n = arr->m_array->GetSize();
    for (int i = 0; i < n; ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        int r = -1;
        if (auto* v = eo->get_item_by_name("bank"))
            if (auto* t = v->get_string_value(true)) r = std::atoi(t);
        if (r < 0 || r >= kUf1RmeBankCount) continue;
        SubBankLed& a = out.rmeBankLed[r];
        a = SubBankLed{};
        rgb(eo->get_item_by_name("color"), a.color);
        rgb(eo->get_item_by_name("inactive_color"), a.inactiveColor);
        if (auto* v = eo->get_item_by_name("brightness"))
            a.brightness = brightnessFromName(v->get_string_value());
        if (auto* v = eo->get_item_by_name("inactive_brightness"))
            a.inactiveBrightness = brightnessFromName(v->get_string_value());
    }
}


// The reader for serializeCcLayer_. Missing keys keep what `out` had (the factory
// set), so a hand-edited file with half a page still loads.
void parseCcLayer_(wdl_json_element* o, midicc::Layer& out)
{
    if (!o || !o->is_object()) return;
    auto num = [](wdl_json_element* e, const char* k, int def) {
        if (auto* v = e->get_item_by_name(k))
            if (auto* t = v->get_string_value(true)) return std::atoi(t);
        return def;
    };
    auto flag = [](wdl_json_element* e, const char* k, bool def) {
        if (auto* v = e->get_item_by_name(k))
            if (auto* t = v->get_string_value(true))
                return std::strcmp(t, "true") == 0 || std::strcmp(t, "1") == 0;
        return def;
    };
    if (auto* a = o->get_item_by_name("outputs"); a && a->is_array() && a->m_array) {
        out.outputs.clear();
        for (int i = 0; i < a->m_array->GetSize(); ++i)
            if (auto* e = a->enum_item(i))
                if (auto* t = e->get_string_value()) out.outputs.push_back(t);
    }
    if (auto* v = o->get_item_by_name("input"))
        if (auto* t = v->get_string_value()) out.inputDevice = t;
    out.followItems    = flag(o, "follow_items", out.followItems);
    out.defaultChannel = std::clamp(num(o, "default_channel", out.defaultChannel), 1, 16);
    auto* pages = o->get_item_by_name("pages");
    if (!pages || !pages->is_array() || !pages->m_array) return;
    // Five pages = written before the V-POT page existed (27.10.2026): they were
    // soft-key bank 1..5 and stay on those keys, pages 1..5 now.
    const int shift = pages->m_array->GetSize() == 5 ? 1 : 0;
    for (int p = 0; p < pages->m_array->GetSize() && p + shift < midicc::kPages; ++p) {
        wdl_json_element* po = pages->enum_item(p);
        if (!po || !po->is_object()) continue;
        for (int k = 0; k < midicc::kKindCount; ++k) {
            const auto kind = static_cast<midicc::Kind>(k);
            auto* arr = po->get_item_by_name(kCcKindKeys_[k]);
            if (!arr || !arr->is_array() || !arr->m_array) continue;
            for (int i = 0; i < arr->m_array->GetSize() && i < midicc::countOf(kind); ++i) {
                wdl_json_element* co = arr->enum_item(i);
                if (!co || !co->is_object()) continue;
                midicc::Control& c = out.pages[p + shift].at(kind, i);
                c.channel = std::clamp(num(co, "ch", c.channel), 0, 16);
                c.number  = std::clamp(num(co, "n", c.number), -1, 127);
                c.hiRes   = flag(co, "hr", c.hiRes);
                if (auto* v = co->get_item_by_name("beh"))
                    if (auto* t = v->get_string_value())
                        c.behaviour = std::strcmp(t, "hold") == 0
                            ? midicc::Behaviour::Hold : midicc::Behaviour::Toggle;
                if (auto* v = co->get_item_by_name("name"))
                    if (auto* t = v->get_string_value()) c.name = t;
                c.colour  = num(co, "col", c.colour);
            }
        }
    }
}

void parseCcPresets_(wdl_json_element* root, Config& out)
{
    auto* arr = root->get_item_by_name("cc_presets");
    if (!arr || !arr->is_array() || !arr->m_array) return;
    for (int i = 0; i < arr->m_array->GetSize(); ++i) {
        wdl_json_element* eo = arr->enum_item(i);
        if (!eo || !eo->is_object()) continue;
        CcPreset p;
        if (auto* v = eo->get_item_by_name("name"))
            if (auto* t = v->get_string_value()) p.name = t;
        if (p.name.empty()) continue;
        parseCcLayer_(eo->get_item_by_name("layer"), p.layer);
        out.ccPresets.push_back(std::move(p));
    }
}

bool parseLayer_(wdl_json_element* lobj, Layer& out)
{
    if (!lobj || !lobj->is_object()) return false;
    if (auto* v = lobj->get_item_by_name("name"))
        if (auto* s = v->get_string_value()) out.name = s;
    if (auto* v = lobj->get_item_by_name("auto_when_mixer_visible"))
        if (auto* s = v->get_string_value(true))
            out.autoWhenMixerVisible = (std::strcmp(s, "true") == 0 || std::strcmp(s, "1") == 0);
    if (auto* v = lobj->get_item_by_name("vpot_default_mode"))
        if (auto* s = v->get_string_value()) out.vpotDefaultMode = s;
    if (auto* v = lobj->get_item_by_name("kind"))
        if (auto* s = v->get_string_value())
            out.kind = std::strcmp(s, "midi_cc") == 0 ? LayerKind::MidiCc : LayerKind::Reaper;
    if (auto* v = lobj->get_item_by_name("midi_cc"); v && v->is_object()) {
        out.ccUsed = true;
        parseCcLayer_(v, out.cc);
    }
    if (out.kind == LayerKind::MidiCc) out.ccUsed = true;
    auto* bobj = lobj->get_item_by_name("bindings");
    if (!bobj || !bobj->is_object()) return true;
    const int n = bobj->m_array ? bobj->m_array->GetSize() : 0;
    for (int i = 0; i < n; ++i) {
        const char* key = bobj->enum_item_name(i);
        wdl_json_element* be = bobj->enum_item(i);
        if (!key || !be || !be->is_object()) continue;
        ButtonId bid = fromName(key);
        if (bid == ButtonId::None) continue;  // forward-compat: skip unknown keys
        Binding bd;

        if (auto* v = be->get_item_by_name("behavior"))
            bd.behavior = behaviorFromName(v->get_string_value());
        if (auto* v = be->get_item_by_name("label"))
            if (auto* s = v->get_string_value()) bd.label = s;
        if (auto* v = be->get_item_by_name("color"); v && v->is_array()) {
            for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
                if (auto* s = v->enum_item(k)->get_string_value(true)) {
                    int x = std::atoi(s);
                    if (x < 0) x = 0; else if (x > 255) x = 255;
                    bd.color[k] = static_cast<uint8_t>(x);
                }
            }
        }
        if (auto* v = be->get_item_by_name("brightness"))
            bd.brightness = brightnessFromName(v->get_string_value());
        if (auto* v = be->get_item_by_name("inactive_color"); v && v->is_array()) {
            for (int k = 0; k < 3 && k < v->m_array->GetSize(); ++k) {
                if (auto* s = v->enum_item(k)->get_string_value(true)) {
                    int x = std::atoi(s);
                    if (x < 0) x = 0; else if (x > 255) x = 255;
                    bd.inactiveColor[k] = static_cast<uint8_t>(x);
                }
            }
        } else {
            // Pre-split configs only carried `color`. Mirror it into
            // inactiveColor so quantising into the same palette entry
            // keeps the old visual identity.
            bd.inactiveColor[0] = bd.color[0];
            bd.inactiveColor[1] = bd.color[1];
            bd.inactiveColor[2] = bd.color[2];
        }
        if (auto* v = be->get_item_by_name("inactive_brightness"))
            bd.inactiveBrightness = brightnessFromName(v->get_string_value());
        if (auto* v = be->get_item_by_name("led_show_when_empty"))
            if (auto* s = v->get_string_value(true))
                bd.ledShowWhenEmpty = (std::strcmp(s, "true") == 0
                                    || std::strcmp(s, "1") == 0);
        if (auto* v = be->get_item_by_name("label_user"))
            if (auto* s = v->get_string_value(true))
                bd.labelIsUserSet = (std::strcmp(s, "true") == 0
                                  || std::strcmp(s, "1") == 0);

        // New-schema matrix. Both `short` and `long` are optional —
        // missing slots stay at default (Noop).
        if (auto* v = be->get_item_by_name("short"))
            parseMatrixRow_(v, bd.shortPress);
        dropUnreachablePlainLed_(bd);
        if (auto* v = be->get_item_by_name("long"); v && v->is_object()) {
            bd.hasLongPress = true;
            parseMatrixRow_(v, bd.longPress);
        }
        if (auto* v = be->get_item_by_name("double"); v && v->is_object()) {
            bd.hasDoublePress = true;
            parseMatrixRow_(v, bd.doublePress);
        }

        // Old-schema fallback: pre-modifier-matrix configs carried bare
        // `type`/`action`/`param`/`midi` + `long_press` at the binding
        // level. Both the binding object and the `long_press` object
        // happen to use the same {type,action,param,midi:{}} shape that
        // parseSlotFields_ already understands — re-use it. Skipped if
        // the new matrix already populated the corresponding plain slot.
        ActionSlot& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        if (slotIsEmpty_(sp)) parseSlotFields_(be, sp);
        if (auto* lp = be->get_item_by_name("long_press"); lp && lp->is_object()
            && slotIsEmpty_(bd.longPress[static_cast<int>(Modifier::Plain)])) {
            bd.hasLongPress = true;
            parseSlotFields_(lp, bd.longPress[static_cast<int>(Modifier::Plain)]);
        }

        // Migration: rename the legacy `fine_modifier` builtin to the
        // generic `mod_shift` so it slots into the new modifier framework.
        if (sp.type == ActionType::Builtin && sp.action == "fine_modifier") {
            sp.action = "mod_shift";
        }
        // Migration: the UF1's Strip Mode builtin was `uf1_strip_mode`; it is
        // now named after its UF8 counterpart (ssl_strip_mode_toggle) because
        // the two are one feature with a half per device, and the UF1 gained
        // the with-GUI variant too (Frank 2026-08-09).
        if (sp.type == ActionType::Builtin && sp.action == "uf1_strip_mode") {
            sp.action = "uf1_strip_mode_toggle";
        }
        // Migration: the UF1 nav cross moved from the zoom pad to the Jog-Mode
        // nav (Frank 2026-08-06). Rename the legacy zoom_* default in place on
        // those FIVE buttons only — the UF8 zoom pad keeps zoom_*.
        if (sp.type == ActionType::Builtin) {
            struct NavMig { ButtonId id; const char* from; const char* to; };
            static const NavMig kNavMig[] = {
                { ButtonId::Uf1NavUp,     "zoom_up",     "jog_nav_up"     },
                { ButtonId::Uf1NavDown,   "zoom_down",   "jog_nav_down"   },
                { ButtonId::Uf1NavLeft,   "zoom_left",   "jog_nav_left"   },
                { ButtonId::Uf1NavRight,  "zoom_right",  "jog_nav_right"  },
                { ButtonId::Uf1NavCentre, "zoom_center", "jog_nav_center" },
            };
            for (const auto& m : kNavMig)
                if (bid == m.id && sp.action == m.from) { sp.action = m.to; break; }
        }
        // Migration: send/receive routing builtins were originally split
        // by physical output (`send_all_3_vpot`, `send_all_3_fader`,
        // `send_this_vpot`, `send_this_fader`, plus recv_* twins). They
        // collapsed to a single name + a "Flip" param (0 = Faders,
        // 1 = V-Pots) — strip the suffix and set the param accordingly.
        if (sp.type == ActionType::Builtin) {
            auto endsWith = [](const std::string& s, const char* suffix) {
                const size_t n = std::strlen(suffix);
                return s.size() >= n
                    && std::strncmp(s.c_str() + s.size() - n, suffix, n) == 0;
            };
            if ((sp.action.rfind("send_all_", 0) == 0
              || sp.action.rfind("recv_all_", 0) == 0
              || sp.action == "send_this_vpot" || sp.action == "send_this_fader"
              || sp.action == "recv_this_vpot" || sp.action == "recv_this_fader")) {
                if (endsWith(sp.action, "_vpot")) {
                    sp.action.resize(sp.action.size() - 5);
                    sp.param = 1;   // Flip → V-Pots
                } else if (endsWith(sp.action, "_fader")) {
                    sp.action.resize(sp.action.size() - 6);
                    sp.param = 0;   // Default → Faders
                }
            }
        }

        alignModifierBehavior_(bd);
        out.bindings[bid] = std::move(bd);
    }
    return true;
}

// v5 → v6: convert "type=Builtin, action=empty" entries to Noop so
// they stop silently no-op'ing on press and are visible-to-fix in
// the Settings editor. This ALSO walks every modifier slot and the
// long-press matrix.
void upgradeEmptyBuiltinSlots_(Layer& L)
{
    auto fix = [](ActionStep& sp) {
        if (sp.type == ActionType::Builtin && sp.action.empty()) {
            sp.type = ActionType::Noop;
        }
    };
    for (auto& kv : L.bindings) {
        Binding& bd = kv.second;
        for (int m = 0; m < kModifierCount; ++m) {
            fix(bd.shortPress[m]);
            for (auto& step : bd.shortPress[m].extraSteps) fix(step);
            fix(bd.longPress[m]);
            for (auto& step : bd.longPress[m].extraSteps) fix(step);
            fix(bd.doublePress[m]);
            for (auto& step : bd.doublePress[m].extraSteps) fix(step);
        }
    }
}

// v4 → v5 reset: wipe ALL Auto-row + Zoom-pad colours to white.
// Frank 2026-05-07: factory hardware-default colours are not wanted —
// every LED is user-chosen via Settings → Bindings. Configs created
// before this rule had auto_*/zoom_* coloured by seedFactoryDefaults_
// and/or the old in-parseLayer migration. This one-shot upgrade
// resets them to white so the editor presents a blank canvas.
// Buttons whose binding the user has explicitly recoloured to
// something OTHER than the previous factory value are left alone
// (the upgrade only touches bindings whose colour exactly matches
// the historical hardcoded swatch).
void upgradeStripFactoryColours_(Layer& L)
{
    struct Reset { const char* action; uint8_t r, g, b; };
    static constexpr Reset kResets[] = {
        {"auto_read",    0,   255,   0},
        {"auto_write",   255, 0,     0},
        {"auto_trim",    255, 128,   0},
        {"auto_latch",   255, 0,     0},
        {"auto_touch",   255, 255,   0},
        {"zoom_up",      0,   255,   0},
        {"zoom_down",    255, 255,   0},
        {"zoom_center",  255, 0,     0},
    };
    for (auto& kv : L.bindings) {
        Binding& bd = kv.second;
        ActionStep& sp = bd.shortPress[
            static_cast<int>(Modifier::Plain)];
        if (sp.type != ActionType::Builtin) continue;
        for (const auto& rs : kResets) {
            if (sp.action != rs.action) continue;
            const bool matchesOld =
                (bd.color[0] == rs.r && bd.color[1] == rs.g && bd.color[2] == rs.b);
            if (matchesOld) {
                bd.color[0] = 0xFF; bd.color[1] = 0xFF; bd.color[2] = 0xFF;
                bd.inactiveColor[0] = 0xFF;
                bd.inactiveColor[1] = 0xFF;
                bd.inactiveColor[2] = 0xFF;
            }
            break;
        }
    }
}

// ---- Path helpers ---------------------------------------------------------

std::string configDir_()
{
    const std::string d = host().configDir ? host().configDir() : std::string();
    return d.empty() ? std::string(".") : d;
}

std::string configPath_()
{
    const std::string f = host().configFile ? host().configFile() : std::string();
    return configDir_() + "/" + (f.empty() ? std::string("bindings.json") : f);
}

void ensureConfigDir_()
{
    const std::string d = configDir_();
    struct stat st{};
    if (stat(d.c_str(), &st) == 0) return;
#ifdef _WIN32
    _mkdir(d.c_str());
#else
    mkdir(d.c_str(), 0755);
#endif
}

bool readFile_(const std::string& path, std::string& out)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0) { std::fclose(f); return false; }
    out.resize(static_cast<size_t>(n));
    if (n > 0) std::fread(out.data(), 1, static_cast<size_t>(n), f);
    std::fclose(f);
    return true;
}

bool writeFile_(const std::string& path, const std::string& contents)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(contents.data(), 1, contents.size(), f);
    std::fclose(f);
    return true;
}

bool tryParse_(const std::string& json, Config& out)
{
    wdl_json_parser p;
    wdl_json_element* root = p.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) return false;

    if (auto* v = root->get_item_by_name("version"))
        if (auto* s = v->get_string_value(true)) out.version = std::atoi(s);
    if (auto* v = root->get_item_by_name("active_layer"))
        if (auto* s = v->get_string_value(true)) out.activeLayer = std::atoi(s);
    if (out.activeLayer < 0 || out.activeLayer > 2) out.activeLayer = 0;

    if (auto* arr = root->get_item_by_name("layers"); arr && arr->is_array()) {
        const int n = arr->m_array ? arr->m_array->GetSize() : 0;
        for (int i = 0; i < n && i < 3; ++i) {
            parseLayer_(arr->enum_item(i), out.layers[i]);
        }
    }
    parseUserQuicks_(root, out);
    parseSubBankLeds_(root, out);
    parseSubBankDynamic_(root, out);
    parseBankPresets_(root, out);
    parseUf1BankPresets_(root, out);
    parseUf1SoftBanks_(root, out);
    parseUf1SoftBankDynamic_(root, out);
    parseSoftKeySetNames_(root, out);
    parseUf8SubBankNames_(root, out);
    parseUf1SoftBankNames_(root, out);
    parseRmeBankLeds_(root, out);
    parseUf1JogUser_(root, out);
    parseCcPresets_(root, out);
    return true;
}

} // namespace

void registerBuiltin(const char* name, BuiltinDescriptor desc)
{
    if (!name || !*name) return;
    g_builtins[name] = std::move(desc);
}

// ⇨ WHAT A PRESS MEANS TO AN ACTION (Bindings.h, BuiltinKind). Written at
// startup by whoever registered the builtin, read by dispatch and the editor.
namespace { std::unordered_map<std::string, BuiltinKind> g_builtinKinds; }

void setBuiltinKind(const std::string& name, BuiltinKind kind) { g_builtinKinds[name] = kind; }

bool builtinRegistered(const std::string& name) { return g_builtins.count(name) != 0; }

BuiltinKind builtinKind(const std::string& name)
{
    if (auto it = g_builtinKinds.find(name);
        it != g_builtinKinds.end() && it->second != BuiltinKind::Auto)
        return it->second;
    return builtinHasState(name) ? BuiltinKind::Select : BuiltinKind::Once;
}

bool isModifierBuiltin(const std::string& name)
{
    return name == "mod_shift" || name == "mod_cmd" || name == "mod_ctrl";
}

namespace {
bool slotIsModifier_(const ActionSlot& s)
{
    return s.type == ActionType::Builtin && isModifierBuiltin(s.action);
}
} // namespace

PressMode pressModeOf(const Binding& bd)
{
    const ActionSlot& p = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (slotIsModifier_(p)) return p.param == 1 ? PressMode::Toggle : PressMode::Press;
    return bd.behavior == Behavior::Hold ? PressMode::Press : PressMode::Toggle;
}

void setPressMode(Binding& bd, PressMode mode)
{
    if (mode == PressMode::Press) bd.behavior = Behavior::Hold;
    else if (bd.behavior == Behavior::Hold) bd.behavior = Behavior::Toggle;
    for (ActionSlot& s : bd.shortPress) {
        if (!slotIsModifier_(s)) continue;
        s.param = (mode == PressMode::Toggle) ? 1 : 0;
        bd.behavior = (mode == PressMode::Toggle) ? Behavior::Toggle : Behavior::Hold;
    }
}

bool offersPressChoice(const Binding& bd,
                       const std::function<bool(const std::string& action, int section)>& reaperIsToggle)
{
    bool any = false;
    for (const ActionSlot& s : bd.shortPress) {
        const int n = stepCount(s);
        for (int i = 0; i < n; ++i) {
            const ActionStep& st = stepAt(s, i);
            if (st.type == ActionType::Noop) continue;
            any = true;
            if (st.type == ActionType::Builtin
                && (isModifierBuiltin(st.action)
                    || builtinKind(st.action) == BuiltinKind::Switch))
                return true;
            if (st.type == ActionType::Reaper && reaperIsToggle
                && reaperIsToggle(st.action, st.section))
                return true;
        }
    }
    // A stored Hold stays visible so it can be switched back.
    return any && bd.behavior == Behavior::Hold;
}

bool runBuiltin(const std::string& name, bool firing, bool pressed)
{
    if (name.empty()) return false;
    auto it = g_builtins.find(name);
    if (it == g_builtins.end()) return false;
    if (it->second.runWithStep) {
        ActionStep a;
        a.type   = ActionType::Builtin;
        a.action = name;
        it->second.runWithStep(firing, pressed, a);
        return true;
    }
    if (!it->second.run) return false;
    it->second.run(firing, pressed, 0);
    return true;
}

bool invokeBuiltin(const std::string& name, int param)
{
    if (name.empty()) return false;
    auto it = g_builtins.find(name);
    if (it == g_builtins.end() || !it->second.run) return false;
    it->second.run(/*firing*/ true, /*pressed*/ false, param);
    return true;
}

// Bumped each time we ship a default-binding change that needs to
// reach existing configs. load() runs every defined upgrade step in
// order, then writes the bumped version back so the upgrade is
// idempotent across REAPER restarts.
// v7 (2026-05-13): Quick = user-key-bank container refactor. The flat
// 12 × 8 UserBank model is gone; per-layer LayerUserQuicks (3 quicks ×
// 6 sub-banks × 8 slots) replaces it. Old v6 "user_banks" data is
// discarded on upgrade (clean slate per Frank's resolved Q6).
// Quick factory bindings become quick_select_1/2/3 (Layer 0 Q1/Q2 keep
// the SSL CS/BC focus side-effect; everywhere else they are pure
// user-Quick toggles).
// v6 (2026-05-07): clean up corrupt "type=Builtin, action=empty"
// entries left behind by the Settings UI's combo-picker race (user
// clicks Built-in radio, picks no name in the combo, dirty flag
// triggers setBinding with an unsalvageable entry that silently
// no-ops on press). Convert those entries to Noop so they're at
// least UI-fixable (currently they sit corrupt forever).
// v5 (2026-05-07): zoom + auto factory colours abolished — every LED
// is user-chosen. v4→v5 upgrade resets the historical hardcoded
// swatches (auto_read/green, zoom_up/green, …) back to white.
// v4 (2026-05-07): unused — bumped only to gate the colour-migration
// fix that landed mid-day; superseded by v5 the same day.
// v8 (2026-05-13): undo the Layer-1 Q1/Q2 Quick-select mapping from v7.
// v7's factory swap to quick_select_1/2 broke the SSL CS/BC plug-in
// labels + soft-key dispatch on Layer 1 (engaging g_activeQuick[0]
// routed the top-soft-key row to empty user-Quick slots). Q1/Q2 go
// back to domain_cs/domain_bc Momentary. Q3 stays quick_select_3.
// v9 (2026-05-13): backfill the Quick + Layer-select bindings that
// seedFactoryDefaults_ now puts on Layer 2 + 3 but that historical
// configs are missing. Without them the layer-indicator + Quick-
// button LEDs sit dark on Layer 2/3 (resolveLed_ returns Off when
// the active layer has no binding for the button) and the user-
// Quick render never engages because pressing Q1/Q2/Q3 finds no
// builtin to fire. Also rewrites stale domain_cs / domain_bc that
// older factories planted on Layer 2 + 3's Q1/Q2 — those make no
// sense outside Layer 1 and were Frank's surface complaint
// ("Quick 1 + 2 show same values as Layer 1 instead of empty").
// v10 (2026-05-13): drop the dead-builtin set entirely
// (quick_select_X / user_domain_X / show_user_bank / layer_select
// param-form) and migrate every binding that referenced them to
// the surviving builtins: quick_select_N → softkey_bank_(L×3+N) for
// the binding's owning layer; user_domain_N → same; show_user_bank
// → Noop; "layer_select" + param → layer_select_(param+1). Toggle
// behaviour for Quick is gone — Frank 2026-05-13: "Toggle für Quick
// macht null Sinn".
// v11 (2026-05-13): backfill the Soft-Key Bank selectors
// (VPotBank / SoftKey1Bank..SoftKey5Bank) on Layer 2 + 3 in
// historical configs. Without those entries the buttons were
// dead on the upper layers — pressing them did nothing.
// v12 (2026-05-13): add per-(Layer, Quick) Sub-Bank LED overrides
// (SubBankLed). Lets each (L, Q) coordinate define its own 6
// V-POT/Soft 1-5 LED colours so engaged Quick contexts are
// visually distinguishable. Default-construct on existing configs
// (white/bright/dim) — no behaviour change until the user starts
// setting overrides in the editor.
// v13 (2026-05-14): introduce named Soft-Key Bank presets — a flat
// list of {name, slots[8]} entries stored alongside the userQuicks.
// Persisted under the top-level "bank_presets" key. Older configs
// load with an empty list (no migration needed; presets are an
// additive feature). The Bindings → Sub-Bank cell editor exposes
// Save/Recall/Rename/Delete.
// v14 (2026-06-16): Shift+360 → learn_hud_toggle backfill (see
// upgradeBackfillShift360LearnHud_) — owned by main / the Learn-HUD work.
// v15 (2026-06-10): UF1 buttons routed through Bindings (new UF1 ButtonIds).
// Backfill Layer-1 transport + Solo/Cut/Sel factory defaults into older
// configs (upgradeBackfillUf1Buttons_) so the UF1 keeps working post-upgrade.
// (Was authored as v14 on the UF1 branch; renumbered to v15 on rebase since
// main already took v14 for the Shift+360 migration.)
// v16 (2026-07-31): UF1 controls that were hardcoded fall-throughs in
// onUf1Event (SHIFT, ENC push, FLIP, MASTER, 5-8, V-Pot pushes, Bank ◄ ►,
// Page ◄ ►) become real factory-default bindings. Same upgradeBackfillUf1Buttons_
// backfills their MISSING slots into older configs (find-guarded → idempotent,
// so re-running the v15 transport/nav fills is a no-op).
// v17 (2026-07-31): secondary transport +SHIFT = the 6 REAPER automation modes
// (SSL UF1 silk labels OFF/READ/WRT/TRIM/LTCH/TCH). upgradeBackfillUf1Automation_
// fills the empty Shift slots into older configs (leaves Plain + any user edit).
// v24 (2026-08-11): the UF1 Page ◄ ► gain a LONG press → uf1_dyn_bank_page, so
// paging INSIDE a dynamic soft-key bank has its own gesture instead of taking
// over "5-8" (which is the channel group again). upgradeBackfillUf1ArrowLongPress_
// fills only an UNTOUCHED long-press slot.
// 26: soft-key modifier SETS. sub_bank_dynamic / uf1_soft_bank_dynamic gained a
// "mod" key (absent reads as Plain, so old files need no migration step). This
// sat at 25 by accident for a few hours: the revert of the bank-swap experiment
// took the bump with it while the schema changes stayed.
// 27: sub_bank_leds gained the same "mod" key — a modifier set can wear its own
// Sub-Bank cell colour. Absent reads as Plain, and a set only writes an entry
// once it has claimed one, so an old file restores to exactly what it painted
// before: both sets on Plain's colour. No migration step.
// 30: the Fades jog mode. The per-mode nav block grew from 25 to 30 ids, so
// upgradeBackfillUf1Buttons_ runs once more to seed the five Fades keys on a
// config that predates them.
// 29: the per-mode nav ids seeded with labels ("ZOOM \xE2\x96\xB2" and friends) for the
// few hours v28 existed. The UF1 prints nothing beside the cross, so those are
// invisible AND they stop the label following the action once bound. Cleared for
// anyone who caught v28.
// 28: the nav cross gained 25 per-mode ButtonIds. Dispatch resolves the cross
// through the active Jog Mode, so an older config has NO binding for it until
// upgradeBackfillUf1Buttons_ seeds them — that pass now runs for < 28 too.
// v34 (2026-09-01): UserQuick::name — a Soft-Key SET now has a name and a number
// of its own (1..9 since the SSL rows joined as 8 and 9, softKeySetToLayerQuick;
// this line said 1..7 until they did). The number is what a binding points
// at, so a set can be engaged from any key instead of only from its Quick button.
// Additive: an unnamed set reads as "Set N", which is what every set was before.
// v33 (2026-09-01): UserQuickSubBank::name — the UF1's bank name, now for the
// UF8's Sub-Banks too, keyed by (layer, quick, sub-bank, modifier set). The UF8
// has no display to announce it on, so it surfaces in the mode-change banner and
// in the focused-track panel instead. Purely additive, same as v32 below.
// v32 (2026-08-26): uf1SoftBankName — a user name per UF1 soft-key bank and
// modifier set, announced on the time display when the bank is switched. Purely
// additive: an older config simply has none, and every reader treats an empty
// name as "no name given", which is also the shipped state.
// v48 (2026-09-23): a long-press slot can repeat while the key is held
// ("repeat" / "repeat_ms" per slot). Additive: a file without them repeats
// nothing, which is what every binding did before.
// v47 (2026-09-22): the two TotalMix banks end up on 2 and 3 exactly once —
// the v46 move left a copy behind where the seed had already written one
// (tidyRmeSideCarDynBanks_).
// v46 (2026-09-22): snapshots and layouts move from RME side-car banks 3 and 4
// to 2 and 3, now that Main has left bank 2 (moveRmeSideCarBanks34to23_).
// v45 (2026-09-22): Main comes OFF the second RME side-car bank again — the
// MASTER key at the fader does it now (unseedRmeSideCarBank2_).
// v44 (2026-09-22): RME side-car banks 3 and 4 become the dynamic TotalMix
// Snapshots and Layouts banks, where they are still empty (seedRmeSideCarBank34_).
// v49 (2026-09-25): the first RME side-car bank gets its second half (the
// Shift set, on 5-8): Ext In, Main, TotalMix, where that set is still empty
// (seedRmeSideCarBankShift_).
// v51 (2026-10-01): the UF8 zoom pad and ENC PUSH get a binding per encoder
// mode, each filled from the key's own binding on its layer
// (fillDerivedUf8EncSlots_), so nothing changes until a mode gets its own.
// v52 (2026-10-01): the jog mode and the encoder mode Lanes. The UF1 cross gets
// its five Lanes slots (upgradeBackfillUf1Buttons_ fills missing kNavSeed ids,
// green like the rest of the cross), the UF8 its Lanes cross on every layer.
// v56 (2026-10-29): Shift + Layer 2 / 3 enter the Hue / DynaMount UF8
// side-car, where that Shift slot is still empty (seedShiftLayerSideCars_).
// v57 (2026-10-29): Shift + Layer 1 enters the TotalMix side-car the same way.
// v58 (2026-11-16): the UF1's own jog modes. Four more modes on the nav cross
// (Uf1Nav*User1..4, seeded from the physical keys by fillDerivedUf1Slots_), two
// turn bindings per slot (Uf1JogUserNLeft / Right, empty) and uf1_jog_user
// (name, kind, divider). Additive: a file without them has four empty slots.
constexpr int kCurrentBindingsVersion = 58;

// v7→v8: restore Layer-1 Q1/Q2 to the SSL CS/BC Momentary builtins.
// Only touches bindings that exactly match the v7 factory swap (so
// users who customised these slots themselves keep their choice).
void upgradeRestoreLayer1Quicks_(Layer& L1)
{
    auto restore = [&](ButtonId id, const char* fromAction,
                       const char* toAction, const char* label) {
        auto it = L1.bindings.find(id);
        if (it == L1.bindings.end()) return;
        Binding& bd = it->second;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        if (sp.type != ActionType::Builtin) return;
        if (sp.action != fromAction) return;
        // Reset short-press to a clean Builtin slot pointing at the
        // canonical CS/BC focus builtin. Behavior flips back to
        // Momentary; label restored to the SSL-style 2-char tag.
        sp = ActionSlot{};
        sp.type     = ActionType::Builtin;
        sp.action   = toAction;
        bd.label    = label;
        bd.behavior = Behavior::Momentary;
    };
    restore(ButtonId::Quick1, "quick_select_1", "domain_cs", "CS");
    restore(ButtonId::Quick2, "quick_select_2", "domain_bc", "BC");
}

// v8→v9: ensure every layer carries the factory-baseline bindings
// for Layer-select + Quick. Missing entries are filled; stale entries
// on L2/L3 (Quick1=domain_cs, Quick2=domain_bc) get rewritten to the
// canonical user-Quick toggles. Layer-1 user customisations survive
// because we only touch L1 Q1/Q2 if they're already the v7-style
// quick_select_* (handled by v7→v8 above) — v9 doesn't re-touch L1.
// ⛔ ON A TOP SOFT-KEY, ssl_softkey's PARAM IS THE KEY, not a choice. It says
// which of the eight slots of the current SSL row the key selects, so key N must
// carry N. Anything else and the key picks a neighbour's parameter, silently: the
// label above it still reads its own name.
//
// It got out of step because Copy/Paste in the schematic used to write the layer
// binding for every tile, including these — closed on 2026-08-18 when the two
// kinds of soft-key were routed to their own stores, but nothing repaired the
// configs it had already touched. Frank's key 2 carried param 0 and key 1's
// label, so In Trim, HMF Gain and Comp Mix, all of them slot 1 in their row,
// were dead on the second V-Pot (2026-09-09).
//
// Runs on EVERY load, not behind a version gate: the invariant is permanent and
// the damage predates any version we could key on. A user who wants a key to
// hold a fixed SSL parameter has the ssl_bank_* builtins, which exist for it.
void enforceSslSoftKeySlotParam_(Config& c)
{
    for (int li = 0; li < 3; ++li) {
        auto& L = c.layers[li];
        for (int i = 0; i < 8; ++i) {
            const ButtonId id = static_cast<ButtonId>(
                static_cast<int>(ButtonId::TopSoftKey1) + i);
            auto it = L.bindings.find(id);
            if (it == L.bindings.end()) continue;
            for (int m = 0; m < kModifierCount; ++m) {
                auto fix = [i](ActionSlot& s) {
                    if (s.type == ActionType::Builtin
                        && s.action == "ssl_softkey")
                        s.param = i;
                };
                fix(it->second.shortPress[m]);
                fix(it->second.longPress[m]);
                fix(it->second.doublePress[m]);
            }
        }
    }
}

void upgradeBackfillQuickAndLayerLeds_(Config& c)
{
    auto fillIfMissing = [](Layer& L, ButtonId id, const char* action,
                            Behavior beh, const char* label) {
        if (L.bindings.find(id) != L.bindings.end()) return;
        Binding bd;
        bd.behavior = beh;
        bd.label    = label;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Builtin;
        sp.action = action;
        L.bindings[id] = bd;
    };
    auto rewriteIfMatches = [](Layer& L, ButtonId id, const char* fromAction,
                               const char* toAction, const char* label) {
        auto it = L.bindings.find(id);
        if (it == L.bindings.end()) return false;
        Binding& bd = it->second;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        if (sp.type != ActionType::Builtin) return false;
        if (sp.action != fromAction) return false;
        sp = ActionSlot{};
        sp.type     = ActionType::Builtin;
        sp.action   = toAction;
        bd.label    = label;
        bd.behavior = Behavior::Toggle;
        return true;
    };

    for (int li = 0; li < 3; ++li) {
        Layer& L = c.layers[li];
        fillIfMissing(L, ButtonId::Layer1,
                      "layer_select_1", Behavior::Momentary, "LAYER 1");
        fillIfMissing(L, ButtonId::Layer2,
                      "layer_select_2", Behavior::Momentary, "LAYER 2");
        fillIfMissing(L, ButtonId::Layer3,
                      "layer_select_3", Behavior::Momentary, "LAYER 3");
    }
    // Layer 1: keep the canonical domain_cs/bc on Q1/Q2 + quick_select_3
    // on Q3. Only fill missing slots — don't stomp user customisations.
    {
        Layer& L1 = c.layers[0];
        fillIfMissing(L1, ButtonId::Quick1,
                      "domain_cs",      Behavior::Momentary, "CS");
        fillIfMissing(L1, ButtonId::Quick2,
                      "domain_bc",      Behavior::Momentary, "BC");
        fillIfMissing(L1, ButtonId::Quick3,
                      "quick_select_3", Behavior::Toggle,    "Q3");
    }
    // Layers 2 + 3: rewrite stale domain_cs / domain_bc → quick_select_*
    // (Layer 1's CS/BC focus only makes sense on Layer 1), then fill
    // anything still missing.
    for (int li = 1; li <= 2; ++li) {
        Layer& L = c.layers[li];
        rewriteIfMatches(L, ButtonId::Quick1, "domain_cs",
                         "quick_select_1", "Q1");
        rewriteIfMatches(L, ButtonId::Quick2, "domain_bc",
                         "quick_select_2", "Q2");
        fillIfMissing(L, ButtonId::Quick1,
                      "quick_select_1", Behavior::Toggle, "Q1");
        fillIfMissing(L, ButtonId::Quick2,
                      "quick_select_2", Behavior::Toggle, "Q2");
        fillIfMissing(L, ButtonId::Quick3,
                      "quick_select_3", Behavior::Toggle, "Q3");
    }
}

// v10 → v11: seed the Soft-Key Bank selectors on Layer 2 + 3 for
// configs whose seedFactoryDefaults_ ran before those bindings
// moved out of L1-only territory.
void upgradeBackfillBankSelectorsAllLayers_(Config& c)
{
    static const ButtonId kBankIds[6] = {
        ButtonId::VPotBank,
        ButtonId::SoftKey1Bank, ButtonId::SoftKey2Bank,
        ButtonId::SoftKey3Bank, ButtonId::SoftKey4Bank,
        ButtonId::SoftKey5Bank,
    };
    static const char* kBankLabels[6] = {
        "V-POT", "BANK 1", "BANK 2", "BANK 3", "BANK 4", "BANK 5",
    };
    auto fillIfMissing = [](Layer& L, ButtonId id, const char* action,
                            const char* label, int param) {
        if (L.bindings.find(id) != L.bindings.end()) return;
        Binding bd;
        bd.behavior = Behavior::Momentary;
        bd.label    = label;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Builtin;
        sp.action = action;
        sp.param  = param;
        L.bindings[id] = bd;
    };
    for (int li = 1; li <= 2; ++li) {
        auto& L = c.layers[li];
        for (int i = 0; i < 6; ++i) {
            fillIfMissing(L, kBankIds[i], "softkey_bank_select",
                          kBankLabels[i], i);
        }
    }
}

// v13 → v14: backfill Shift+360 → Learn-HUD on the UF8 + UC1 360 buttons for
// configs seeded before this default existed. Only fills an EMPTY Shift slot,
// so a user who already bound Shift+360 to something keeps it. Frank 2026-06-16.
void upgradeBackfillShift360LearnHud_(Config& c)
{
    auto fill = [](Layer& L, ButtonId id) {
        auto it = L.bindings.find(id);
        if (it == L.bindings.end()) return;   // button unbound entirely → leave
        auto& sp = it->second.shortPress[static_cast<int>(Modifier::Shift)];
        if (!sp.action.empty()) return;        // user already uses Shift+360
        sp.type   = ActionType::Builtin;
        sp.action = "learn_hud_toggle";
        sp.param  = 0;
        sp.label  = "LEARN";
    };
    fill(c.layers[0], ButtonId::Btn360);
    fill(c.layers[0], ButtonId::Uc1Btn360);
}

// ⇨ EVERY ACTION SLOT IN THE CONFIG, NOT JUST THE LAYER MAPS.
// A soft-key does not live in layers[L].bindings — it lives in one of the two
// soft-key stores. The cleanup migrations walked the layer maps only, so a
// soft-key left sitting on a retired builtin (quick_select_N, show_user_bank,
// uf1_transport) was never rewritten and fired nothing for ever, with the picker
// still showing a plausible name (Frank 2026-08-18).
// `fn` gets the layer the slot belongs to — the retire-quick migration needs it
// to compute the replacement jump. The UF1 bank store and the bank presets are
// global/coordinate-free, so they are handed layer 0, where their factory
// assignments live.
template <typename F>
void forEachActionSlot_(Config& c, F&& fn)
{
    auto doBinding = [&fn](int layer, Binding& bd) {
        for (int m = 0; m < kModifierCount; ++m) {
            fn(layer, bd.shortPress[m]);
            fn(layer, bd.longPress[m]);
            fn(layer, bd.doublePress[m]);
        }
    };
    for (int li = 0; li < 3; ++li) {
        for (auto& kv : c.layers[li].bindings) doBinding(li, kv.second);
        for (int qi = 0; qi < kQuicksPerLayer; ++qi)
            for (int bi = 0; bi < kSubBanksPerQuick; ++bi)
                for (int si = 0; si < kSlotsPerSubBank; ++si)
                    doBinding(li, c.userQuicks[li].quicks[qi]
                                     .subBanks[bi].slots[si]);
    }
    for (int b = 0; b < kUf1SoftBankStore; ++b)
        for (int si = 0; si < kUf1SoftBankSlots; ++si)
            doBinding(0, c.uf1SoftBanks[b][si]);
    for (auto& p : c.bankPresets)
        for (int si = 0; si < kSlotsPerSubBank; ++si) {
            doBinding(0, p.slots[si]);
            // A preset's Shift half is bindings like any other, and this walk
            // is not a version-gated migration: both of its callers also run
            // unconditionally on every load as the belt-and-suspenders scrub
            // for retired builtins. Without this line a dead action in a
            // preset's Shift half would survive every sanitize there is
            // (Frank 2026-09-02).
            if (p.hasShift) doBinding(0, p.shiftSlots[si]);
        }
    // The UF1 preset list is bindings like any other, and for the same reason:
    // a dead builtin sitting in one would otherwise outlive every scrub.
    for (auto& p : c.uf1BankPresets)
        for (int si = 0; si < kUf1SoftBankSlots; ++si) {
            doBinding(0, p.slots[si]);
            if (p.hasShift) doBinding(0, p.shiftSlots[si]);
        }
}

// v9 → v10: scrub the dead builtins out of every binding slot
// (shortPress + longPress, all modifier rows). Maps each old action
// to its surviving equivalent. The replacement for quick_select_N /
// user_domain_N depends on the layer the binding lives on — Quick-N
// engaged on layer L maps to softkey_bank_(L*3+N+1) (1-indexed).
void upgradeRetireQuickSelect_(Config& c)
{
    auto migrateSlot = [](int layer, ActionSlot& s) {
        if (s.type != ActionType::Builtin) return;
        const std::string& a = s.action;
        auto isQuickFamily = [&](int& outN) {
            if (a == "quick_select_1" || a == "user_domain_1") { outN = 0; return true; }
            if (a == "quick_select_2" || a == "user_domain_2") { outN = 1; return true; }
            if (a == "quick_select_3" || a == "user_domain_3") { outN = 2; return true; }
            return false;
        };
        int qN = -1;
        if (isQuickFamily(qN)) {
            char buf[24];
            snprintf(buf, sizeof(buf), "softkey_bank_%d",
                          layer * 3 + qN + 1);
            s.action = buf;
            return;
        }
        if (a == "show_user_bank") {
            // The flat-bank model is gone. The action is a pure no-op.
            // Clear the slot so the picker shows it as unbound rather
            // than carrying a phantom builtin reference.
            s = ActionSlot{};
            return;
        }
        if (a == "layer_select") {
            // param 0..2 → layer_select_1..3
            const int p = s.param;
            if (p >= 0 && p <= 2) {
                char buf[24];
                snprintf(buf, sizeof(buf), "layer_select_%d", p + 1);
                s.action = buf;
                s.param  = 0;
            } else {
                s = ActionSlot{};
            }
            return;
        }
    };
    forEachActionSlot_(c, migrateSlot);
    for (int li = 0; li < 3; ++li) {
        for (auto& kv : c.layers[li].bindings) {
            Binding& bd = kv.second;
            // Behavior was Toggle for the Quick buttons under the old
            // model — flip to Momentary so the new softkey_bank_N
            // press semantics match the factory default.
            const ButtonId id = kv.first;
            if (id == ButtonId::Quick1 || id == ButtonId::Quick2
             || id == ButtonId::Quick3) {
                if (bd.behavior == Behavior::Toggle) {
                    bd.behavior = Behavior::Momentary;
                }
            }
        }
    }
}

// Rewrite bindings that reference the RETIRED UF1 builtins (removed
// 2026-07-30 — REAPER already owns those functions). A stale reference
// would dispatch to a missing builtin and silently no-op, which is exactly
// the "transport geht nicht" bug on configs seeded by the earlier build.
//   uf1_transport (param = Uf1TransportOp Play0/Stop1/Rec2/Rwd3/Ffw4)
//     → the stock REAPER action it now defaults to (label preserved).
//   uf1_solo_focused / uf1_mute_focused / uf1_select_focused
//     → cleared; Solo/Cut/Sel now fire natively from onUf1Event's direct
//       handler, so the binding is dead weight.
// Idempotent (once rewritten to Reaper / cleared, nothing matches) — runs
// on every load via the always-on sanitize pass.
void upgradeRetireUf1Builtins_(Config& c)
{
    auto migrateSlot = [](ActionSlot& s) {
        if (s.type != ActionType::Builtin) return;
        const std::string& a = s.action;
        if (a == "uf1_transport") {
            static const char* kAct[5] =
                { "1007", "1016", "1013", "40042", "40043" };
            const int p = s.param;
            s.type   = ActionType::Reaper;
            s.action = (p >= 0 && p <= 4) ? kAct[p] : "1007";
            s.param  = 0;
            return;
        }
        if (a == "uf1_solo_focused" || a == "uf1_mute_focused"
         || a == "uf1_select_focused") {
            s = ActionSlot{};
            return;
        }
    };
    forEachActionSlot_(c, [&](int /*layer*/, ActionSlot& s) { migrateSlot(s); });
}

// Sanitize the Sub-Bank-selector + Quick-button bindings against
// data corruption from previous migrations. Two distinct cases:
//
// 1) *Bank cells (VPotBank, SoftKey1-5Bank). These are HARD-CODED
//    invariants: drawSubBankCellEditor_ doesn't expose a Bindings
//    picker so a user cannot legitimately customize the action.
//    Force action='softkey_bank_select' with param = cell index.
//    Fixes the case where upgradeRetireQuickSelect_ cleared a stale
//    'show_user_bank' to an empty ActionSlot AND
//    upgradeBackfillBankSelectorsAllLayers_'s fillIfMissing then
//    refused to fill (because the binding key already existed with
//    empty action). Symptom 2026-05-13: Frank's L2.VPotBank +
//    L2.SoftKey1Bank were stuck with action='' → banks 0+1 dark.
//
// 2) Quick cells (Quick1/Quick2/Quick3). Reset to canonical only
//    in narrow cases:
//      a) action is empty (no Builtin name set).
//      b) action is "softkey_bank_N" with N != the cell's canonical
//         and the canonical is itself a "softkey_bank_M" jump (i.e.
//         L1.Q3 + L2/L3 Q1/Q2/Q3). Catches the case where
//         upgradeRetireQuickSelect_ rewrote a user's old
//         quick_select_N on a Quick-M cell into a wrong-target jump.
//         Symptom 2026-05-13: Frank's L1.Q3 = softkey_bank_1
//         (= jump to L1 Q1) → pressing Q3 yanked the ring back.
//    L1.Q1/Q2 canonicals are domain_cs/domain_bc (not jumps); we
//    only reset those when empty so user customizations to other
//    builtins / REAPER actions / cross-layer jumps survive.
//
// v14→v15 (2026-06-10): UF1 buttons moved into the shared Bindings system.
// Transport + Cycle/Click default to stock REAPER actions and are backfilled
// here if an old config lacks them (missing slots only, so a user's own
// customisation survives). Solo/Cut/Sel are NOT backfilled — they fire
// natively on the focused track from onUf1Event's direct handler (Frank
// 2026-07-30, don't reinvent REAPER's own functions), so they can't go dead.
void upgradeBackfillUf1Buttons_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto fillBuiltin = [&](ButtonId id, const char* action, const char* label,
                           Behavior beh = Behavior::Momentary, int param = 0) {
        if (L1.bindings.find(id) != L1.bindings.end()) return;
        Binding bd;
        bd.behavior = beh;
        bd.label    = label;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Builtin;
        sp.action = action;
        sp.param  = param;
        L1.bindings[id] = bd;
    };
    auto fillReaper = [&](ButtonId id, const char* actionId, const char* label) {
        if (L1.bindings.find(id) != L1.bindings.end()) return;
        Binding bd;
        bd.behavior = Behavior::Momentary;
        bd.label    = label;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        sp.type   = ActionType::Reaper;
        sp.action = actionId;
        L1.bindings[id] = bd;
    };
    // Transport + Cycle/Click backfill to stock REAPER actions (Frank
    // 2026-07-30). Solo/Cut/Sel intentionally NOT filled — fired natively
    // on the focused track from onUf1Event's direct handler, not a binding.
    fillReaper(ButtonId::Uf1Play, "1007",  "PLAY");
    fillReaper(ButtonId::Uf1Stop, "1016",  "STOP");
    fillReaper(ButtonId::Uf1Rec,  "1013",  "REC");
    fillReaper(ButtonId::Uf1Rwd,  "40042", "RWD");
    fillReaper(ButtonId::Uf1Ffw,  "40043", "FFW");
    fillReaper(ButtonId::Uf1Cycle, "1068",  "CYCLE");
    fillReaper(ButtonId::Uf1Click, "40364", "CLICK");
    fillBuiltin(ButtonId::Uf1Btn360, "uf1_time_display_step", "360\xC2\xB0");
    fillBuiltin(ButtonId::Uf1NavUp,     "jog_nav_up",     "JOG \xE2\x96\xB2");
    fillBuiltin(ButtonId::Uf1NavDown,   "jog_nav_down",   "JOG \xE2\x96\xBC");
    fillBuiltin(ButtonId::Uf1NavLeft,   "jog_nav_left",   "JOG \xE2\x97\x82");
    fillBuiltin(ButtonId::Uf1NavRight,  "jog_nav_right",  "JOG \xE2\x96\xB8");
    fillBuiltin(ButtonId::Uf1NavCentre, "jog_nav_center", "FOCUS");
    // ⇨ AND THE 30 PER-MODE NAV IDS (v27→v28 for the first 25, v29→v30 for
    // the five Fades ones).
    // A config written before either of those lacks the ids entirely, and since
    // the dispatch resolves the cross through the active mode, a missing entry
    // means a DEAD cross — not a fallback. Backfilled from the same table the
    // factory seed uses, and only where the slot is missing, so anyone who has
    // already bound one keeps it.
    for (const auto& n : kNavSeed) {
        const bool wasMissing = L1.bindings.find(n.id) == L1.bindings.end();
        fillBuiltin(n.id, n.action, n.label, n.beh);
        // Only on a slot we just created — never overwrite a Shift the user set.
        if (wasMissing && n.shiftAction) {
            auto& sh = L1.bindings[n.id].shortPress[static_cast<int>(Modifier::Shift)];
            sh.type   = n.shiftReaper ? ActionType::Reaper : ActionType::Builtin;
            sh.action = n.shiftAction;
        }
    }
    // v15→v16 (2026-07-31): controls that were hardcoded fall-throughs in
    // onUf1Event are now real factory-default bindings. Backfill the MISSING
    // slots on older configs (a user's own customisation, if any, survives;
    // a slot the user explicitly cleared to empty stays a stored empty entry
    // and so is NOT refilled — intended, since the hardcoded default is gone).
    fillBuiltin(ButtonId::Uf1Shift,       "mod_shift",               "SHIFT",       Behavior::Hold);
    fillBuiltin(ButtonId::Uf1ChannelPush, "show_focused_plugin_gui", "ENC PUSH");
    fillBuiltin(ButtonId::Uf1Flip,        "uf1_flip",                "FLIP",        Behavior::Toggle);
    fillBuiltin(ButtonId::Uf1Master,      "uf1_master",              "MASTER",      Behavior::Toggle);
    fillBuiltin(ButtonId::Uf1FiveToEight, "uf1_five_to_eight",       "5-8");
    fillBuiltin(ButtonId::Uf1Vpot1Push, "uf1_vpot_reset", "V-POT 1 PUSH", Behavior::Momentary, 0);
    fillBuiltin(ButtonId::Uf1Vpot2Push, "uf1_vpot_reset", "V-POT 2 PUSH", Behavior::Momentary, 1);
    fillBuiltin(ButtonId::Uf1Vpot3Push, "uf1_vpot_reset", "V-POT 3 PUSH", Behavior::Momentary, 2);
    fillBuiltin(ButtonId::Uf1Vpot4Push, "uf1_vpot_reset", "V-POT 4 PUSH", Behavior::Momentary, 3);
    fillBuiltin(ButtonId::Uf1BankLeft,  "uf1_bank_step", "BANK \xE2\x97\x82", Behavior::Momentary, -1);
    fillBuiltin(ButtonId::Uf1BankRight, "uf1_bank_step", "BANK \xE2\x96\xB8", Behavior::Momentary, +1);
    fillBuiltin(ButtonId::Uf1ArrowLeft, "uf1_page_step", "PAGE \xE2\x97\x82", Behavior::Momentary, -1);
    fillBuiltin(ButtonId::Uf1ArrowRight,"uf1_page_step", "PAGE \xE2\x96\xB8", Behavior::Momentary, +1);
}

// v16→v17: seed the SHIFT slots of the 6 secondary-transport buttons with the
// automation modes (SSL UF1 silk labels OFF/READ/WRT/TRIM/LTCH/TCH). Fills ONLY
// an EMPTY Shift slot, so a user's own Shift edit — and the Plain slot — survive.
void upgradeBackfillUf1Automation_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto fillShift = [&](ButtonId id, const char* action, const char* label) {
        Binding& bd = L1.bindings[id];   // default-creates the binding if missing
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Shift)];
        if (sp.type != ActionType::Noop || !sp.action.empty()) return;  // already assigned
        sp.type   = ActionType::Builtin;
        sp.action = action;
        sp.label  = label;
    };
    fillShift(ButtonId::Uf1SecLeft,  "auto_off",   "OFF");
    fillShift(ButtonId::Uf1SecRight, "auto_read",  "READ");
    fillShift(ButtonId::Uf1Cycle,    "auto_write", "WRT");
    fillShift(ButtonId::Uf1Click,    "auto_trim",  "TRIM");
    fillShift(ButtonId::Uf1SecKey1,  "auto_latch", "LTCH");
    fillShift(ButtonId::Uf1SecKey2,  "auto_touch", "TCH");
}

// v17→v18 (2026-07-31): the channel encoder gains a LONG-PRESS factory
// default → uf1_encoder_ch_select (snap back to Channel Select). Backfill
// only when the user hasn't already set their own long-press on the push —
// explicit assignments always win, and a slot the user deliberately cleared
// stays cleared (hasLongPress off with an empty Plain slot is left alone,
// matching the "don't resurrect a cleared default" rule).
void upgradeBackfillUf1EncoderLong_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto it = L1.bindings.find(ButtonId::Uf1ChannelPush);
    // Missing entirely → default-create so the push still gets the long-press
    // (mirrors upgradeBackfillUf1Buttons_ default-create behaviour).
    Binding& bd = (it == L1.bindings.end())
                      ? L1.bindings[ButtonId::Uf1ChannelPush]
                      : it->second;
    if (bd.hasLongPress) return;   // user (or a prior run) already set one
    bd.hasLongPress = true;
    auto& lp  = bd.longPress[static_cast<int>(Modifier::Plain)];
    lp.type   = ActionType::Builtin;
    lp.action = "uf1_encoder_ch_select";
}

// v18→v19 (2026-08-03): SEL becomes first-class bindable on UF1 + UF8.
// The single-press select stays NATIVE (unchanged); this only seeds the
// new DOUBLE-press factory default → `show_fx_chain` (open the FX chain
// of the just-selected track). Seeded on Layer 1 (the UF8/UF1 default
// layer) for both the UF1 SEL (ButtonId::Uf1Sel) and the shared UF8 SEL
// (ButtonId::Uf8Select). Only fills an EMPTY double slot — an explicit
// user assignment (or a slot they deliberately cleared) is never
// resurrected (matches upgradeBackfillUf1EncoderLong_).
// v19→v20 (2026-08-10): the UF1's single SOFT key (above the fader display)
// gets a factory default of Pin Set. It shipped unbound, so a config written
// before today carries either nothing for it or an assignment its owner made
// on purpose. Fill ONLY the empty case — an own binding, or a slot deliberately
// cleared to Noop with an action string, is left exactly as it is.
// ⛔ THE SOFT KEY WORE THE NAME OF A DIFFERENT ACTION. It fires
// temp_selset_pin_uf1_channel — the UF8 factory bank calls that one "Pin
// Focused"'s sibling and calls temp_selset_recall "Pin Set" — but its factory
// LABEL said "PIN SET", which is the recall. So the same two words named two
// different things on the same rig, and the UF1 bank built on 2026-09-09 put
// the correct pair ("PIN THIS CH" / "PIN SET") right next to the wrong one
// (Frank 2026-09-10: asked what the thing is actually called on the UF8,
// because the two names together were maximally confusing.)
// Rewrites only where the label is still exactly the old factory string on a
// key still bound to that action — a name the user typed is never touched.
// ⚠ ALL FIVE SLOTS: the physical key and the four per-view copies, because
// fillDerivedUf1Slots_ (v35, the day before) copied the wrong label into them.
// v36→v37: the above-fader V-Pot push becomes a real binding. It was hardcoded
// in the input path and shipped with no slot at all, so the editor showed an
// empty SHORT PRESS over a key that centres pan every day (Frank 2026-09-10).
// Fills ONLY an untouched slot — a user who bound this key kept nothing to lose
// before, but one who bound it since is not overwritten.
void upgradeUf1AboveVpotPush_(Config& c)
{
    Layer& L1 = c.layers[0];
    Binding& bd = L1.bindings[ButtonId::Uf1VpotAbovePush];   // default-creates
    auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (sp.type != ActionType::Noop || !sp.action.empty()) return;
    sp.type   = ActionType::Builtin;
    sp.action = "uf1_above_vpot_push";
    bd.label    = "V-POT PUSH";
    bd.behavior = Behavior::Momentary;
}

// v37→v38: uf1_above_vpot_pan is gone with the parameter mirroring it toggled,
// so a v37 config carries a long press on a built-in that no longer exists —
// a dead action the editor would still list. Removed, and only where it is
// still exactly that seed.
void upgradeUf1AboveVpotDropPanLong_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto it = L1.bindings.find(ButtonId::Uf1VpotAbovePush);
    if (it == L1.bindings.end()) return;
    Binding& bd = it->second;
    auto& lp = bd.longPress[static_cast<int>(Modifier::Plain)];
    if (lp.type != ActionType::Builtin || lp.action != "uf1_above_vpot_pan")
        return;
    lp.type   = ActionType::Noop;
    lp.action.clear();
    lp.label.clear();
    lp.param  = 0;
    bd.hasLongPress = false;
}

void upgradeUf1SoftKeyPinLabel_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto fix = [&L1](ButtonId id) {
        auto it = L1.bindings.find(id);
        if (it == L1.bindings.end()) return;
        Binding& bd = it->second;
        if (bd.label != "PIN SET") return;
        const auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        if (sp.type != ActionType::Builtin
            || sp.action != "focus_set_toggle_uf1_channel") return;
        bd.label = "PIN THIS CH";
    };
    fix(ButtonId::Uf1ChannelSoftKey);
    for (int v = 0; v < kUf1ViewCountForKeys; ++v)
        fix(perViewUf1Id(ButtonId::Uf1ChannelSoftKey, v));
}

// v38→v39: the Focus Set family is renamed. "temp_selset_*" said nothing about
// what it belongs to, "pin" meant both the clutch AND taking a track in, and
// "focused" was a third idea of "which track" beside the selection — three
// reasons the same eight actions kept being mistaken for each other (Frank
// 2026-09-10: the whole feature is built AND named confusingly, both at once).
// The identifiers move with the names so nothing keeps the old
// vocabulary alive; every binding is rewritten here.
// ⚠ pin_focused is GONE, not renamed. It took REAPER's last-touched track,
// which is the idea being retired; a binding on it becomes focus_set_add, which
// takes the selection and pins in the same press, i.e. what it was reached for.
// ⚠ THE REAPER ACTION IDS DO NOT MOVE. REASIXTY_FOCUS_* are bound in keyboards
// and other scripts and are not ours to rename.
void upgradeRenameFocusSet_(Config& c)
{
    static const struct { const char* from; const char* to; } kRen[] = {
        { "temp_selset_recall",             "focus_set_pin" },
        { "temp_selset_add",                "focus_set_add" },
        { "temp_selset_remove",             "focus_set_remove" },
        { "temp_selset_toggle_selected",    "focus_set_toggle" },
        { "temp_selset_set_from_selection", "focus_set_replace" },
        { "temp_selset_clear",              "focus_set_clear" },
        { "temp_selset_pin_uf1_channel",    "focus_set_toggle_uf1_channel" },
        { "temp_selset_scroll",             "focus_set_scroll" },
        { "temp_selset_pin_focused",        "focus_set_add" },
    };
    forEachActionSlot_(c, [](int, ActionStep& sp) {
        if (sp.type != ActionType::Builtin || sp.action.empty()) return;
        for (const auto& r : kRen)
            if (sp.action == r.from) { sp.action = r.to; return; }
    });
}

// v39→v40 (2026-09-14): focus_set_toggle_uf1_channel gained a param that names
// the PANEL HALF it addresses (0 = the fader side's channel, 1 = the focused
// one). A UF1 soft-key bank drives the four DISPLAY keys, which are the right
// half, so every copy of the action sitting in one of those banks wants 1. Until
// now the param had no meaning for this action, so there is no user choice here
// to overwrite: a 0 in a bank slot is the old default, not a decision. The
// physical keys in c.layers are untouched — the UF1's own SOFT key is on the
// LEFT half and 0 is correct there.
// v40→v41 (2026-09-15): jog_content_drag only works as a HOLD. It needs BOTH key
// edges — the press arms the grab, the release decides between dropping what was
// dragged and falling back to the spotlight zoom — and only Behavior::Hold fires
// the handler on the release. A binding stored as Momentary or Toggle therefore
// arms the grab and never lets go: in Items mode the centre key looked completely
// dead, because the zoom sits on exactly that release (Frank 2026-09-15: "Druck
// auf Center Button in Item Jog-Mode macht NICHTS"). His razor twin had Hold and
// worked; the Items one had Toggle.
// Not a user choice being overwritten: any other behaviour is broken by
// construction for this action, and the factory has always seeded Hold.
void upgradeContentDragIsHold_(Config& c)
{
    auto carries = [](const Binding& bd) {
        for (const auto& sp : bd.shortPress)
            if (sp.type == ActionType::Builtin && sp.action == "jog_content_drag")
                return true;
        for (const auto& lp : bd.longPress)
            if (lp.type == ActionType::Builtin && lp.action == "jog_content_drag")
                return true;
        return false;
    };
    for (auto& L : c.layers)
        for (auto& kv : L.bindings)
            if (carries(kv.second)) kv.second.behavior = Behavior::Hold;
    for (int b = 0; b < kUf1SoftBankStore; ++b)
        for (int sl = 0; sl < kUf1SoftBankSlots; ++sl)
            if (carries(c.uf1SoftBanks[b][sl]))
                c.uf1SoftBanks[b][sl].behavior = Behavior::Hold;
}

void upgradeUf1FocusChanSide_(Config& c)
{
    for (int b = 0; b < kUf1SoftBankStore; ++b)
        for (int sl = 0; sl < kUf1SoftBankSlots; ++sl) {
            Binding& bd = c.uf1SoftBanks[b][sl];
            for (auto* set : { &bd.shortPress, &bd.longPress })
                for (auto& step : *set)
                    if (step.type == ActionType::Builtin
                        && step.action == "focus_set_toggle_uf1_channel")
                        step.param = 1;
        }
}

void upgradeBackfillUf1SoftKey_(Config& c)
{
    Layer& L1 = c.layers[0];
    Binding& bd = L1.bindings[ButtonId::Uf1ChannelSoftKey];   // default-creates
    auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (sp.type != ActionType::Noop || !sp.action.empty()) return;
    sp.type     = ActionType::Builtin;
    sp.action   = "focus_set_toggle_uf1_channel";
    // ⇨ THE KEY'S NAME, NOT THE SET'S. The factory seed puts it in
    // Binding::label (mkBuiltin does), this backfill put it in ActionSlot::label
    // — and the two mean different things: a slot label belongs to a modifier
    // SET, a Binding label names the key. On a config that came through here the
    // auto-label refresh then had nothing of its own to replace, so rebinding
    // the key left "PIN SET" on the display over an action it no longer fires:
    // forum 4.2 all over again, for pre-v20 configs only.
    bd.label    = "Focus Chan";
    bd.behavior = Behavior::Toggle;
}

// v20→v21 (2026-08-10, same day): the SOFT key's v20 seed was
// temp_selset_recall, which only flips the clutch — press it on a fresh set and
// nothing is pinned, because nothing is IN the set. The seed is now
// temp_selset_pin_uf1_channel, which pins the shown channel AND engages in one
// press. Rewrites ONLY the exact v20 seed on the exact button: v20 existed for
// about an hour and never shipped, so that value there is ours, not a choice.
// Any other action on the key — including one the user picked — is left alone.
void upgradeUf1SoftKeyPinChannel_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto it = L1.bindings.find(ButtonId::Uf1ChannelSoftKey);
    if (it == L1.bindings.end()) return;
    auto& sp = it->second.shortPress[static_cast<int>(Modifier::Plain)];
    if (sp.type != ActionType::Builtin) return;
    if (sp.action != "focus_set_pin") return;
    sp.action = "focus_set_toggle_uf1_channel";
}

// v21→v22 (2026-08-10): key 1 (the one under the SOLO CLR caption) gains its
// SSL factory assignment, REAPER action 40340 "Unsolo all tracks". Backfill
// ONLY when the plain slot is still empty — a key the user has bound is theirs,
// and this runs on every existing config. The Shift slot (LTCH / auto_latch) is
// untouched.
// v28→v29 (2026-08-18): drop the labels v28 seeded onto the nav cross. Only
// where the user has not claimed one — a name someone typed is theirs, even on a
// key that cannot show it.
// v30→v31 (2026-08-20): the per-mode nav ids exist on these configs but carry
// the default white ACTIVE colour, because the green the cross actually lit with
// was a constant in the painter. Now that the painter reads the binding, an
// untouched config would light white and the editor would agree with it — right,
// but not what anyone has been looking at. So: paint the factory green in, and
// ONLY where the binding still carries the factory white, so a colour someone
// chose is never overwritten.
void upgradeUf1NavActiveColour_(Config& c)
{
    Layer& L1 = c.layers[0];
    for (const auto& n : kNavSeed) {
        auto it = L1.bindings.find(n.id);
        if (it == L1.bindings.end()) continue;
        Binding& bd = it->second;
        if (bd.color[0] != 0xFF || bd.color[1] != 0xFF || bd.color[2] != 0xFF)
            continue;                                  // the user picked one
        bd.color[0] = 0x00; bd.color[1] = 0xFF; bd.color[2] = 0x66;
    }
}

// v52: the five UF1 Lanes slots (missing in every older file; the backfill
// leaves every other slot alone) in the cross's green, and the UF8 Lanes cross.
void upgradeLanesCross_(Config& c)
{
    upgradeBackfillUf1Buttons_(c);
    Layer& L1 = c.layers[0];
    for (const ButtonId id : { ButtonId::Uf1NavUpLanes, ButtonId::Uf1NavDownLanes,
                               ButtonId::Uf1NavLeftLanes, ButtonId::Uf1NavRightLanes,
                               ButtonId::Uf1NavCentreLanes }) {
        auto it = L1.bindings.find(id);
        if (it == L1.bindings.end()) continue;
        Binding& bd = it->second;
        if (bd.color[0] != 0xFF || bd.color[1] != 0xFF || bd.color[2] != 0xFF) continue;
        bd.color[0] = 0x00; bd.color[1] = 0xFF; bd.color[2] = 0x66;
    }
    seedUf8LanesCross_(c);
    fillDerivedUf8EncSlots_(c);
}

// v53: Shift + centre of the Lanes cross plays the comp lane instead of
// lane_play_toggle (a step always leaves one lane playing, so the toggle could
// only silence it). Only where the slot still holds the v52 factory value.
void upgradeLanesShiftCentre_(Config& c)
{
    auto swap = [](Binding& bd) {
        auto& sh = bd.shortPress[static_cast<int>(Modifier::Shift)];
        if (sh.type == ActionType::Builtin && sh.action == "lane_play_toggle")
            sh.action = "lane_play_comp";
    };
    auto it = c.layers[0].bindings.find(ButtonId::Uf1NavCentreLanes);
    if (it != c.layers[0].bindings.end()) swap(it->second);
    constexpr int kLanes = kUf8EncModeCountForKeys - 1;    // EncoderMode::Lanes
    for (Layer& L : c.layers) {
        auto jt = L.bindings.find(perEncModeUf8Id(ButtonId::ZoomCenter, kLanes));
        if (jt != L.bindings.end()) swap(jt->second);
    }
}

// v55: Comp here is needed once, to start the comp (Frank 02.10.2026). Shift +
// centre becomes Comp here (was: play the comp lane, which a tap on the centre
// now does), and the UF8 ENC PUSH in Lanes becomes A/B (was: Comp here). Only
// where the factory value still stands.
void upgradeLanesCompHereToShift_(Config& c);

// v54: the centre of the Lanes cross (UF1 and UF8, the centre) becomes the HOLD
// lane_comp_paint: tap = Comp here as before, held + wheel/encoder = paint. Only where the slot still holds the factory Comp here.
void upgradeLanesCentrePaint_(Config& c)
{
    auto swap = [](Binding& bd) {
        auto& p = bd.shortPress[static_cast<int>(Modifier::Plain)];
        if (p.type != ActionType::Builtin || p.action != "lane_comp_here") return;
        p.action = "lane_comp_paint";
        bd.behavior = Behavior::Hold;
    };
    auto it = c.layers[0].bindings.find(ButtonId::Uf1NavCentreLanes);
    if (it != c.layers[0].bindings.end()) swap(it->second);
    constexpr int kLanes = kUf8EncModeCountForKeys - 1;    // EncoderMode::Lanes
    for (Layer& L : c.layers) {
        auto jt = L.bindings.find(perEncModeUf8Id(ButtonId::ZoomCenter, kLanes));
        if (jt != L.bindings.end()) swap(jt->second);
    }
}

void upgradeLanesCompHereToShift_(Config& c)
{
    const int S = static_cast<int>(Modifier::Shift);
    const int P = static_cast<int>(Modifier::Plain);
    auto shiftSwap = [&](Binding& bd) {
        auto& sh = bd.shortPress[S];
        if (bd.shortPress[P].action == "lane_comp_paint"
            && sh.type == ActionType::Builtin && sh.action == "lane_play_comp")
            sh.action = "lane_comp_here";
    };
    auto it = c.layers[0].bindings.find(ButtonId::Uf1NavCentreLanes);
    if (it != c.layers[0].bindings.end()) shiftSwap(it->second);
    constexpr int kLanes = kUf8EncModeCountForKeys - 1;    // EncoderMode::Lanes
    for (Layer& L : c.layers) {
        auto jt = L.bindings.find(perEncModeUf8Id(ButtonId::ZoomCenter, kLanes));
        if (jt != L.bindings.end()) shiftSwap(jt->second);
        auto pt = L.bindings.find(perEncModeUf8Id(ButtonId::ChannelPush, kLanes));
        if (pt != L.bindings.end()) {
            auto& p = pt->second.shortPress[P];
            if (p.type == ActionType::Builtin && p.action == "lane_comp_here")
                p.action = "lane_ab";
        }
    }
}

void upgradeClearUf1NavLabels_(Config& c)
{
    Layer& L1 = c.layers[0];
    for (const auto& n : kNavSeed) {
        auto it = L1.bindings.find(n.id);
        if (it == L1.bindings.end()) continue;
        if (it->second.labelIsUserSet) continue;
        it->second.label.clear();
    }
}

void upgradeBackfillUf1SoloClear_(Config& c)
{
    Layer& L1 = c.layers[0];
    Binding& bd = L1.bindings[ButtonId::Uf1SecKey1];   // default-creates
    auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (sp.type != ActionType::Noop || !sp.action.empty()) return;
    sp.type   = ActionType::Reaper;
    sp.action = "40340";
    sp.label  = "SOLO CLR";
}

// v22→v23 (2026-08-10): Fine stops being a hardcoded special case on key 2 and
// becomes the `uf1_fine_toggle` builtin, so it shows up in the editor with a
// label and can be moved like anything else. Backfill only into an empty plain
// slot. Frank's reason for keeping it THERE by default: the firmware prints
// "FINE CTRL 2" above that key and we cannot change that text.
void upgradeBackfillUf1Fine_(Config& c)
{
    Layer& L1 = c.layers[0];
    Binding& bd = L1.bindings[ButtonId::Uf1SecKey2];   // default-creates
    auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (sp.type != ActionType::Noop || !sp.action.empty()) return;
    sp.type     = ActionType::Builtin;
    sp.action   = "uf1_fine_toggle";
    sp.label    = "FINE";
    bd.behavior = Behavior::Toggle;
}

// v23→v24 (2026-08-11): the UF1 Page ◄ ► gain a LONG press → uf1_dyn_bank_page,
// so paging INSIDE a dynamic soft-key bank stops fighting "5-8" for the key.
// Backfill ONLY into an untouched long-press slot — a long press the user has
// assigned is theirs.
void upgradeBackfillUf1ArrowLongPress_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto seedLong = [&](ButtonId id, int param) {
        Binding& bd = L1.bindings[id];        // default-creates if missing
        if (bd.hasLongPress) return;          // user / prior run already set it
        auto& lp = bd.longPress[static_cast<int>(Modifier::Plain)];
        if (lp.type != ActionType::Noop || !lp.action.empty()) return;
        bd.hasLongPress = true;
        lp.type   = ActionType::Builtin;
        lp.action = "uf1_dyn_bank_page";
        lp.param  = param;
    };
    seedLong(ButtonId::Uf1ArrowLeft,  -1);
    seedLong(ButtonId::Uf1ArrowRight, +1);
}

// v24→v25 (2026-08-18): `labelIsUserSet` is new, so for every config written
// before it the label's ORIGIN has to be inferred once — and it can only be
// inferred by comparing against the factory seed. Anything that differs was
// typed by a human and must never be auto-refreshed from the bound action
// again. Anything identical to the seed is ours, and stays refreshable.
//
// Getting this wrong in the safe-looking direction (mark nothing) would have
// silently renamed keys people had named themselves on their first rebind, so
// the comparison is worth the extra Config. That Config is HEAP-allocated —
// ~940 KB on the stack is an instant Windows load crash
// ([[windows-stack-overflow-config]]), which this project has now paid for
// twice.
void upgradeMarkUserLabels_(Config& c)
{
    auto facPtr = std::make_unique<Config>();
    Config& fac = *facPtr;
    seedFactoryDefaults_(fac);

    auto mark = [](Binding& bd, const Binding* factory) {
        if (bd.label.empty()) return;
        if (factory && factory->label == bd.label) return;   // ours, not theirs
        bd.labelIsUserSet = true;
    };

    for (int li = 0; li < 3; ++li) {
        const auto& facL = fac.layers[li].bindings;
        for (auto& kv : c.layers[li].bindings) {
            const auto it = facL.find(kv.first);
            mark(kv.second, it == facL.end() ? nullptr : &it->second);
        }
    }
    for (int b = 0; b < kUf1SoftBankStore; ++b)
        for (int s = 0; s < kUf1SoftBankSlots; ++s)
            mark(c.uf1SoftBanks[b][s], &fac.uf1SoftBanks[b][s]);
    for (int li = 0; li < 3; ++li)
        for (int q = 0; q < kQuicksPerLayer; ++q)
            for (int sb = 0; sb < kSubBanksPerQuick; ++sb)
                for (int sl = 0; sl < kSlotsPerSubBank; ++sl)
                    mark(c.userQuicks[li].quicks[q].subBanks[sb].slots[sl],
                         &fac.userQuicks[li].quicks[q].subBanks[sb].slots[sl]);
}

// v49→v50 (2026-09-30): SEL's long press becomes a binding. A config from
// before carries none, and long SEL spilled hard-wired, so fill the factory
// default wherever the slot is still empty and off. A long press the user set
// or switched off since v50 is never touched (this runs only below v50).
void upgradeBackfillSelLong_(Config& c)
{
    Layer& L1 = c.layers[0];
    for (ButtonId id : { ButtonId::Uf1Sel, ButtonId::Uf8Select }) {
        Binding& bd = L1.bindings[id];   // default-creates if missing
        if (bd.hasLongPress) continue;
        const auto& lp = bd.longPress[static_cast<int>(Modifier::Plain)];
        if (lp.type != ActionType::Noop || !lp.action.empty()) continue;
        seedSelLong_(L1.bindings, id);
    }
}

void upgradeBackfillSelDouble_(Config& c)
{
    Layer& L1 = c.layers[0];
    auto seedDouble = [&](ButtonId id) {
        Binding& bd = L1.bindings[id];   // default-creates if missing
        if (bd.hasDoublePress) return;   // user / prior run already set it
        auto& dp = bd.doublePress[static_cast<int>(Modifier::Plain)];
        if (dp.type != ActionType::Noop || !dp.action.empty()) return;
        bd.hasDoublePress = true;
        dp.type   = ActionType::Builtin;
        dp.action = "show_fx_chain";
        dp.label  = "FX Chain";
    };
    seedDouble(ButtonId::Uf1Sel);
    seedDouble(ButtonId::Uf8Select);
}

// Both passes preserve color, brightness, inactive*, label, and
// any modifier-row / longPress slots. They only touch
// shortPress[Plain].
void upgradeSanitizeBankAndQuickActions_(Config& c)
{
    FILE* lg = std::fopen(uf8::logPath("rea_sixty.log").c_str(), "a");
    auto logReset = [&](int li, const char* cellName,
                        const std::string& oldAction,
                        const std::string& newAction) {
        if (!lg) return;
        std::fprintf(lg,
            "  [sanitize] L%d %s reset: action='%s' → '%s'\n",
            li + 1, cellName,
            oldAction.empty() ? "(empty)" : oldAction.c_str(),
            newAction.c_str());
    };

    static const ButtonId kBankIds[6] = {
        ButtonId::VPotBank,
        ButtonId::SoftKey1Bank, ButtonId::SoftKey2Bank,
        ButtonId::SoftKey3Bank, ButtonId::SoftKey4Bank,
        ButtonId::SoftKey5Bank,
    };
    static const char* kBankNames[6] = {
        "VPotBank", "SoftKey1Bank", "SoftKey2Bank",
        "SoftKey3Bank", "SoftKey4Bank", "SoftKey5Bank",
    };
    static const char* kBankLabels[6] = {
        "V-POT", "BANK 1", "BANK 2", "BANK 3", "BANK 4", "BANK 5",
    };
    for (int li = 0; li < 3; ++li) {
        auto& L = c.layers[li];
        for (int i = 0; i < 6; ++i) {
            auto it = L.bindings.find(kBankIds[i]);
            if (it == L.bindings.end()) {
                L.bindings[kBankIds[i]] = mkBuiltin(
                    "softkey_bank_select", Behavior::Momentary,
                    kBankLabels[i], 255, 255, 255, i);
                if (lg) {
                    std::fprintf(lg,
                        "  [sanitize] L%d %s created: "
                        "softkey_bank_select param=%d\n",
                        li + 1, kBankNames[i], i);
                }
                continue;
            }
            Binding& bd = it->second;
            auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
            const bool needsAction =
                sp.type != ActionType::Builtin
                || sp.action != "softkey_bank_select";
            const bool needsParam = sp.param != i;
            if (needsAction || needsParam) {
                const std::string oldAction = sp.action;
                sp.type   = ActionType::Builtin;
                sp.action = "softkey_bank_select";
                sp.param  = i;
                if (bd.label.empty()) bd.label = kBankLabels[i];
                if (bd.behavior == Behavior::Toggle) {
                    bd.behavior = Behavior::Momentary;
                }
                logReset(li, kBankNames[i], oldAction,
                         "softkey_bank_select");
            }
        }
    }

    static const ButtonId kQuickIds[3] = {
        ButtonId::Quick1, ButtonId::Quick2, ButtonId::Quick3,
    };
    static const char* kQuickNames[3] = {"Quick1", "Quick2", "Quick3"};
    for (int li = 0; li < 3; ++li) {
        auto& L = c.layers[li];
        for (int qN = 0; qN < 3; ++qN) {
            std::string canonical;
            const char* canonLabel = nullptr;
            bool canonIsJump = false;
            if (li == 0 && qN == 0) {
                canonical  = "domain_cs";
                canonLabel = "CS";
            } else if (li == 0 && qN == 1) {
                canonical  = "domain_bc";
                canonLabel = "BC";
            } else {
                char buf[24];
                snprintf(buf, sizeof(buf),
                              "softkey_bank_%d", li * 3 + qN + 1);
                canonical    = buf;
                canonIsJump  = true;
                canonLabel   = (qN == 0) ? "Q1"
                             : (qN == 1) ? "Q2"
                                         : "Q3";
            }

            auto it = L.bindings.find(kQuickIds[qN]);
            if (it == L.bindings.end()) {
                L.bindings[kQuickIds[qN]] = mkBuiltin(
                    canonical.c_str(), Behavior::Momentary, canonLabel);
                if (lg) {
                    std::fprintf(lg,
                        "  [sanitize] L%d %s created: '%s'\n",
                        li + 1, kQuickNames[qN], canonical.c_str());
                }
                continue;
            }
            Binding& bd = it->second;
            auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];

            const bool actionEmpty =
                sp.type != ActionType::Builtin
                || sp.action.empty();

            // Mismatched-jump: action is "softkey_bank_N" (a layer-
            // jump) pointing elsewhere than this cell's canonical
            // self-jump. Only fires when canonical is itself a jump
            // (otherwise we'd nuke valid cross-jump customizations
            // on L1.Q1/Q2).
            bool mismatchedJump = false;
            if (canonIsJump
                && sp.type == ActionType::Builtin
                && sp.action.rfind("softkey_bank_", 0) == 0
                && sp.action != "softkey_bank_select"
                && sp.action != canonical) {
                mismatchedJump = true;
            }

            if (actionEmpty || mismatchedJump) {
                const std::string oldAction = sp.action;
                sp = ActionSlot{};
                sp.type   = ActionType::Builtin;
                sp.action = canonical;
                sp.param  = 0;
                if (bd.label.empty()) bd.label = canonLabel;
                if (bd.behavior == Behavior::Toggle) {
                    bd.behavior = Behavior::Momentary;
                }
                logReset(li, kQuickNames[qN], oldAction, canonical);
            }
        }
    }

    if (lg) std::fclose(lg);
}

// Upgrade hook: existing configs get factory long-press defaults on
// the FLIP button (send_this / recv_this+Shift) without touching any
// other field. Skipped if the user has already set their own
// long-press for FLIP — explicit assignments always win.
void upgradeFlipLongPress_(Layer& L)
{
    auto it = L.bindings.find(ButtonId::Flip);
    if (it == L.bindings.end()) return;
    Binding& bd = it->second;
    if (bd.hasLongPress) return;
    bd.behavior     = Behavior::Momentary;
    bd.hasLongPress = true;
    auto& lpPlain = bd.longPress[static_cast<int>(Modifier::Plain)];
    lpPlain.type   = ActionType::Builtin;
    lpPlain.action = "send_this";
    lpPlain.param  = 1;
    auto& lpShift = bd.longPress[static_cast<int>(Modifier::Shift)];
    lpShift.type   = ActionType::Builtin;
    lpShift.action = "recv_this";
    lpShift.param  = 1;
}

// v3 upgrade: a previous editor version auto-filled per-binding
// labels for ssl_softkey from the V-POT bank's slot names. ssl_softkey
// is bank-aware though — that label then mis-displayed on every other
// PAGE bank. Clear those auto-filled labels so the runtime falls
// back to the live SSL softkey label per current bank. Only sweeps
// shortPress[Plain] since that's the only slot the auto-fill could
// have touched.
void upgradeSslSoftkeyLabels_(Layer& L)
{
    for (auto& kv : L.bindings) {
        Binding& bd = kv.second;
        auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
        if (sp.type == ActionType::Builtin && sp.action == "ssl_softkey") {
            sp.label.clear();
        }
    }
}

void load()
{
    // Diagnostic: write a raw breadcrumb that bypasses crumb_() entirely,
    // so we can tell whether the crash is in the call to crumb_ (e.g.
    // inline-in-anon-namespace weirdness from e2d4866) or in entering
    // load() at all. If LOAD_ENTERED_RAW appears but no other crumbs do,
    // crumb_ itself is the failure point at this call site.
    {
#ifdef _WIN32
        char tmp[260] = {0};
        char path[260] = {0};
        if (GetTempPathA(260, tmp)) {
            snprintf(path, sizeof(path), "%srea_sixty_init.log", tmp);
        } else {
            std::strcpy(path, "C:\\Windows\\Temp\\rea_sixty_init.log");
        }
        FILE* f = std::fopen(path, "a");
#else
        FILE* f = std::fopen(uf8::logPath("rea_sixty_init.log").c_str(), "a");
#endif
        if (f) { std::fprintf(f, "  bindings:LOAD_ENTERED_RAW\n"); std::fclose(f); }
    }
    crumb_("load enter");
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    crumb_("got mutex");

    std::string contents;
    const std::string cp = configPath_();
    crumb_(cp.c_str());
    if (readFile_(cp, contents) && !contents.empty()) {
        crumb_("file read OK, entering parse/upgrade");
        // Heap-allocate: sizeof(Config) ≈ 600 KB (3 layers × 3 quicks ×
        // 6 sub-banks × 8 bindings × ~1.4 KB each). A stack local blows
        // past Windows's 1 MB main-thread stack in the function
        // prologue before any code runs — manifested as silent
        // STATUS_STACK_OVERFLOW on Windows only (macOS thread stack is
        // larger).
        auto tmpPtr = std::make_unique<Config>();
        Config& tmp = *tmpPtr;
        seedFactoryDefaults_(tmp);     // start from factories so missing fields fall back
        if (tryParse_(contents, tmp)) {
            // One-shot upgrades for configs from older versions. Each
            // step is idempotent (re-running a completed step is a
            // no-op) so the conditional guard is mostly a perf hint.
            if (tmp.version < 2) {
                for (auto& L : tmp.layers) upgradeFlipLongPress_(L);
            }
            if (tmp.version < 3) {
                for (auto& L : tmp.layers) upgradeSslSoftkeyLabels_(L);
            }
            if (tmp.version < 5) {
                for (auto& L : tmp.layers) upgradeStripFactoryColours_(L);
            }
            if (tmp.version < 6) {
                for (auto& L : tmp.layers) upgradeEmptyBuiltinSlots_(L);
            }
            if (tmp.version < 8) {
                upgradeRestoreLayer1Quicks_(tmp.layers[0]);
            }
            if (tmp.version < 9) {
                upgradeBackfillQuickAndLayerLeds_(tmp);
            }
            if (tmp.version < 10) {
                upgradeRetireQuickSelect_(tmp);
            }
            if (tmp.version < 11) {
                upgradeBackfillBankSelectorsAllLayers_(tmp);
            }
            if (tmp.version < 14) {
                upgradeBackfillShift360LearnHud_(tmp);
            }
            // Runs for < 28 as well: v27 configs predate the per-mode nav ids,
            // and without them the cross has no binding to find at all.
            if (tmp.version < 29) {
                upgradeClearUf1NavLabels_(tmp);
            }
            // v29→v30 (2026-08-19): the Fades jog mode adds five more per-mode
            // nav ids, and a v29 config has none of them — the cross would be
            // DEAD in the new mode, not merely unbound. Same reason v27 needed
            // it, so the same backfill runs again: fillBuiltin bails on a slot
            // that already exists, so everything a v29 config carries is left
            // exactly as the user has it and only the five new ids get seeded.
            if (tmp.version < 30) {
                upgradeBackfillUf1Buttons_(tmp);
            }
            // v30→v31 (2026-08-20): give the per-mode nav cross its ACTIVE
            // colour in the binding, where the editor can see it. Runs after the
            // backfill above so the ids it seeds are covered too.
            if (tmp.version < 31) {
                upgradeUf1NavActiveColour_(tmp);
            }
            if (tmp.version < 17) {
                upgradeBackfillUf1Automation_(tmp);
            }
            if (tmp.version < 18) {
                upgradeBackfillUf1EncoderLong_(tmp);
            }
            if (tmp.version < 19) {
                upgradeBackfillSelDouble_(tmp);
            }
            if (tmp.version < 20) {
                upgradeBackfillUf1SoftKey_(tmp);
            }
            if (tmp.version < 21) {
                upgradeUf1SoftKeyPinChannel_(tmp);
            }
            if (tmp.version < 22) {
                upgradeBackfillUf1SoloClear_(tmp);
            }
            if (tmp.version < 23) {
                upgradeBackfillUf1Fine_(tmp);
            }
            if (tmp.version < 24) {
                upgradeBackfillUf1ArrowLongPress_(tmp);
            }
            if (tmp.version < 25) {
                upgradeMarkUserLabels_(tmp);
            }
            if (tmp.version < 35) {
                fillDerivedUf1Slots_(tmp);
            }
            if (tmp.version < 36) {
                upgradeUf1SoftKeyPinLabel_(tmp);
            }
            if (tmp.version < 37) {
                upgradeUf1AboveVpotPush_(tmp);
            }
            if (tmp.version < 38) {
                upgradeUf1AboveVpotDropPanLong_(tmp);
            }
            if (tmp.version < 39) {
                upgradeRenameFocusSet_(tmp);
            }
            if (tmp.version < 40) {
                upgradeUf1FocusChanSide_(tmp);
            }
            if (tmp.version < 41) {
                upgradeContentDragIsHold_(tmp);
            }
            if (tmp.version < 42) {
                // The RME side-car's own banks (10..19) are new; give the first
                // one the control-room keys if it is still empty.
                seedRmeSideCarBank_(tmp);
            }
            // ⛔ REIHENFOLGE: erst Main von Bank 2 runter, dann saeen. Andersherum
            // sieht die Saat Bank 2 belegt, legt nur die Layouts an und die
            // Snapshots fehlen (eine Datei von v43 hat Main noch dort stehen).
            if (tmp.version < 45) {
                unseedRmeSideCarBank2_(tmp);
            }
            if (tmp.version < 44) {
                seedRmeSideCarBank23_(tmp);
            }
            if (tmp.version < 46) {
                moveRmeSideCarBanks34to23_(tmp);
            }
            if (tmp.version < 47) {
                tidyRmeSideCarDynBanks_(tmp);
            }
            if (tmp.version < 49) {
                seedRmeSideCarBankShift_(tmp);
            }
            if (tmp.version < 50) {
                upgradeBackfillSelLong_(tmp);
            }
            if (tmp.version < 51) {
                fillDerivedUf8EncSlots_(tmp);
            }
            if (tmp.version < 52) {
                upgradeLanesCross_(tmp);
            }
            if (tmp.version < 53) {
                upgradeLanesShiftCentre_(tmp);
            }
            if (tmp.version < 54) {
                upgradeLanesCentrePaint_(tmp);
            }
            if (tmp.version < 55) {
                upgradeLanesCompHereToShift_(tmp);
            }
            if (tmp.version < 57) {   // v56 seeded 2 / 3, v57 adds 1; empty slots only
                for (Layer& L : tmp.layers) seedShiftLayerSideCars_(L.bindings);
            }
            if (tmp.version < 58) {
                fillDerivedUf1Slots_(tmp);   // the cross of the four new jog modes
            }
            // Belt-and-suspenders sanitize. Always runs, regardless of
            // version, so any stale references to removed builtins
            // (quick_select_X / user_domain_X / show_user_bank /
            // layer_select param-form) get rewritten even in configs
            // that somehow ended up past v10 without the action-name
            // migration sticking. Idempotent on already-migrated data.
            upgradeRetireQuickSelect_(tmp);
            // Same, for the retired UF1 builtins (uf1_transport /
            // uf1_*_focused) — fixes transport buttons stuck on the removed
            // uf1_transport builtin in configs seeded by the earlier build.
            upgradeRetireUf1Builtins_(tmp);

            // Bank/Quick action sanitize. Always runs. Fixes two
            // 2026-05-13 data-corruption patterns: (1) *Bank cells
            // left empty after show_user_bank → '' cleared and
            // fillIfMissing wouldn't re-fill an existing-but-empty
            // entry; (2) Quick cells with mismatched softkey_bank_N
            // jumps produced by the quick_select_N migration. See
            // upgradeSanitizeBankAndQuickActions_ above for rules.
            upgradeSanitizeBankAndQuickActions_(tmp);

            // Not an upgrade, an invariant: see enforceSslSoftKeySlotParam_.
            enforceSslSoftKeySlotParam_(tmp);

            // Diagnostic snapshot. Dumps the resolved bindings for the
            // load-bearing buttons so "press did nothing" / "LED dark"
            // reports can be diagnosed from a single shared file.
            if (FILE* lg = std::fopen(uf8::logPath("rea_sixty.log").c_str(), "a")) {
                std::fprintf(lg,
                    "[bindings::load] version_read=%d → migrated_to=%d\n",
                    tmp.version, kCurrentBindingsVersion);
                auto dumpBtn = [&](int li, ButtonId id, const char* name) {
                    auto it = tmp.layers[li].bindings.find(id);
                    if (it == tmp.layers[li].bindings.end()) {
                        std::fprintf(lg,
                            "  L%d %-14s : (missing)\n", li + 1, name);
                        return;
                    }
                    const Binding& bd = it->second;
                    const auto& sp =
                        bd.shortPress[static_cast<int>(Modifier::Plain)];
                    std::fprintf(lg,
                        "  L%d %-14s : action='%s' param=%d "
                        "behav=%d  rgb=(%d,%d,%d) bri=%d  "
                        "inact_rgb=(%d,%d,%d) inact_bri=%d\n",
                        li + 1, name,
                        sp.action.c_str(), sp.param,
                        static_cast<int>(bd.behavior),
                        bd.color[0], bd.color[1], bd.color[2],
                        static_cast<int>(bd.brightness),
                        bd.inactiveColor[0], bd.inactiveColor[1],
                        bd.inactiveColor[2],
                        static_cast<int>(bd.inactiveBrightness));
                };
                for (int li = 0; li < 3; ++li) {
                    dumpBtn(li, ButtonId::Layer1, "Layer1");
                    dumpBtn(li, ButtonId::Layer2, "Layer2");
                    dumpBtn(li, ButtonId::Layer3, "Layer3");
                    dumpBtn(li, ButtonId::Quick1, "Quick1");
                    dumpBtn(li, ButtonId::Quick2, "Quick2");
                    dumpBtn(li, ButtonId::Quick3, "Quick3");
                    dumpBtn(li, ButtonId::VPotBank,     "VPotBank");
                    dumpBtn(li, ButtonId::SoftKey1Bank, "SoftKey1Bank");
                    dumpBtn(li, ButtonId::SoftKey2Bank, "SoftKey2Bank");
                    dumpBtn(li, ButtonId::SoftKey3Bank, "SoftKey3Bank");
                    dumpBtn(li, ButtonId::SoftKey4Bank, "SoftKey4Bank");
                    dumpBtn(li, ButtonId::SoftKey5Bank, "SoftKey5Bank");
                }
                std::fclose(lg);
            }
            tmp.version = kCurrentBindingsVersion;
            g_cfg = std::move(tmp);
            // Persist the upgraded config so the next load doesn't
            // re-walk the upgrade chain.
            ensureConfigDir_();
            writeFile_(configPath_(), serialize(g_cfg));
            g_bindingsGen.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }

    // First run, missing file, or parse error: seed factories + persist.
    crumb_("first-run path: seedFactoryDefaults_");
    seedFactoryDefaults_(g_cfg);
    crumb_("first-run path: ensureConfigDir_");
    ensureConfigDir_();
    crumb_("first-run path: writeFile_");
    writeFile_(configPath_(), serialize(g_cfg));
    crumb_("first-run path: done");
    g_bindingsGen.fetch_add(1, std::memory_order_relaxed);
}

void save()
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    ensureConfigDir_();
    writeFile_(configPath_(), serialize(g_cfg));
}

bool exportTo(const std::string& path)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return writeFile_(path, serialize(g_cfg));
}

std::string configPath() { return configPath_(); }

bool importFrom(const std::string& path)
{
    std::string contents;
    if (!readFile_(path, contents) || contents.empty()) return false;

    // Heap-allocate — see load() for sizeof(Config) rationale.
    auto tmpPtr = std::make_unique<Config>();
    Config& tmp = *tmpPtr;
    seedFactoryDefaults_(tmp);
    if (!tryParse_(contents, tmp)) return false;

    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        g_cfg = std::move(tmp);
        ensureConfigDir_();
        writeFile_(configPath_(), serialize(g_cfg));
        g_bindingsGen.fetch_add(1, std::memory_order_relaxed);
    }
    return true;
}

// ---- The RME side-car from another program's file ----------------------------
// ⇨ ORC OWNS THE SIDE-CAR'S BANKS (Frank 25./25.09.2026: "die bänke müssen wir
// den user bauen lassen, mit einer werksbesetzung", edited in ORC). Rea-Sixty
// reads them out of ORC's orc.json into banks kUf1RmeBankBase.. of its own
// store, so every reader (painter, dispatch, lamps) serves them unchanged, and
// never writes them (serializesUf1Bank_). Only those ten banks and the five
// transport keys come across; nothing else in orc.json means anything here.
namespace {
struct SideCarSource {
    std::string             path;
    long long               mtime = -2, size = -2;   // -2 = never looked
    std::unique_ptr<Config> file;                     // null = no file / unreadable
    uint64_t                appliedGen = ~0ull;       // g_bindingsGen after the last copy
};
SideCarSource g_scSrc;   // guarded by g_cfgMutex

bool statFile_(const std::string& path, long long& mtime, long long& size)
{
    return orc_files::fileStamp(path, mtime, size);
}

// Copy what the file holds into g_cfg's RME banks; a missing file leaves them
// empty (no ORC, no RME banks). Caller holds g_cfgMutex.
void applySideCarSourceLocked_()
{
    const Config* f = g_scSrc.file.get();
    for (int r = 0; r < kUf1RmeBankCount; ++r) {
        const int b = kUf1RmeBankBase + r;
        for (int sl = 0; sl < kUf1SoftBankSlots; ++sl)
            g_cfg.uf1SoftBanks[b][sl] = f ? f->uf1SoftBanks[b][sl] : Binding{};
        for (int m = 0; m < kSoftKeyModifierSets; ++m) {
            g_cfg.uf1SoftBankDynamic[b][m] = f ? f->uf1SoftBankDynamic[b][m]
                                               : DynamicBankKind::None;
            g_cfg.uf1SoftBankName[b][m] = f ? f->uf1SoftBankName[b][m] : std::string();
        }
        g_cfg.rmeBankLed[r] = f ? f->rmeBankLed[r] : SubBankLed{};
    }
    g_scSrc.appliedGen = g_bindingsGen.fetch_add(1, std::memory_order_relaxed) + 1;
}

void runSlot_(const ActionSlot& slot, bool firing, bool pressed);   // defined below
void persistLocked_();                                              // defined below

bool isSideCarKey_(ButtonId id)
{
    return id == ButtonId::Uf1Rwd || id == ButtonId::Uf1Ffw || id == ButtonId::Uf1Stop
        || id == ButtonId::Uf1Play || id == ButtonId::Uf1Rec;
}
} // namespace

void setSideCarSource(const std::string& path)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_sideCarBanksForeign.store(true);
    g_scSrc.path  = path;
    g_scSrc.mtime = g_scSrc.size = -2;
}

bool refreshSideCarSource(bool force)
{
    std::string path;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        if (!g_sideCarBanksForeign.load()) return false;
        path = g_scSrc.path;
    }
    long long mt = -1, sz = -1;
    const bool have = statFile_(path, mt, sz);
    bool reread = false;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        reread = force || mt != g_scSrc.mtime || sz != g_scSrc.size;
    }
    std::unique_ptr<Config> parsed;
    if (reread && have) {
        std::string json;
        if (readFile_(path, json) && !json.empty()) {
            // Heap, not stack: sizeof(Config) (see load()). No factory seed: the
            // banks are what the file says, and an empty bank in ORC is empty.
            parsed = std::make_unique<Config>();
            if (!tryParse_(json, *parsed)) parsed.reset();
        }
    }
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (reread) {
        // A file that does not parse (ORC halfway through writing it) keeps what
        // we had; the next look, a second later, sees the finished one.
        if (!have) g_scSrc.file.reset();
        else if (parsed) g_scSrc.file = std::move(parsed);
        else return false;
        g_scSrc.mtime = mt;
        g_scSrc.size  = sz;
        applySideCarSourceLocked_();
        return true;
    }
    // ⇨ AND AGAIN WHENEVER OUR OWN CONFIG WAS REPLACED OR EDITED (load, import,
    // any setter): those write g_cfg whole, banks 10.. included, from our own
    // file. Cheap, ten banks, at the caller's rate.
    if (g_bindingsGen.load(std::memory_order_relaxed) != g_scSrc.appliedGen) {
        applySideCarSourceLocked_();
        return true;
    }
    return false;
}

const ActionSlot* orcKeySlot(const Binding& bd, int mod)
{
    if (mod < 0 || mod >= kModifierCount) return nullptr;
    const ActionSlot& s = bd.shortPress[mod];
    // Only what ORC can run on its own, a TotalMix builtin. A REAPER action in
    // orc.json is ORC's inherited factory layer and means nothing there, so the
    // key stays the host's (Frank 25.09.: "könnte ja an reasixty durchgehen falls
    // nicht besetzt").
    if (s.type != ActionType::Builtin || s.action.rfind("rme_", 0) != 0) return nullptr;
    return &s;
}

bool sideCarKeyBinding(ButtonId id, Binding& out)
{
    if (!isSideCarKey_(id)) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    const Config* f = g_scSrc.file.get();
    if (!f) return false;
    const auto& L = f->layers[std::clamp(f->activeLayer, 0, 2)].bindings;
    auto it = L.find(id);
    if (it == L.end()) return false;
    out = it->second;
    return true;
}

bool dispatchSideCarKey(ButtonId id, bool pressed)
{
    Binding bd;
    if (!sideCarKeyBinding(id, bd)) return false;
    const ActionSlot* slot = orcKeySlot(bd, static_cast<int>(bankModifierSnapshot()));
    if (!slot) return false;
    runSlot_(*slot, /*firing*/ pressed, pressed);
    return true;
}

// ⇨ ONE RME BANK BACK TO THE FACTORY (ORC's soft-key editor, 25.09.2026): the
// same three seeds a fresh file gets, run on an empty config, and only bank
// `rel` of it copied over. So "factory" means exactly what a new install has,
// and there is no second list of it to fall out of step.
void restoreRmeSideCarBank(int rel)
{
    if (rel < 0 || rel >= kUf1RmeBankCount) return;
    auto fresh = std::make_unique<Config>();   // heap: sizeof(Config), see load()
    seedRmeSideCarBank_(*fresh);
    seedRmeSideCarBankShift_(*fresh);
    seedRmeSideCarBank23_(*fresh);
    const int b = kUf1RmeBankBase + rel;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    for (int sl = 0; sl < kUf1SoftBankSlots; ++sl)
        g_cfg.uf1SoftBanks[b][sl] = fresh->uf1SoftBanks[b][sl];
    for (int m = 0; m < kSoftKeyModifierSets; ++m) {
        g_cfg.uf1SoftBankDynamic[b][m] = fresh->uf1SoftBankDynamic[b][m];
        g_cfg.uf1SoftBankName[b][m]    = fresh->uf1SoftBankName[b][m];
    }
    g_cfg.rmeBankLed[rel] = fresh->rmeBankLed[rel];
    persistLocked_();
}

bool exportLayerTo(int layer, const std::string& path)
{
    if (layer < 0 || layer > 2) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return writeFile_(path, serializeOneLayer_(g_cfg, layer));
}

bool importLayerFrom(int layer, const std::string& path)
{
    if (layer < 0 || layer > 2) return false;
    std::string contents;
    if (!readFile_(path, contents) || contents.empty()) return false;

    wdl_json_parser p;
    wdl_json_element* root = p.parse(contents.c_str(),
                                     static_cast<int>(contents.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) return false;

    // Accept both the wrapped {"type":"layer", ...} form and a bare layer
    // object (no "type" field) for forward-compat with hand-edited files.
    wdl_json_element* layerObj = nullptr;
    if (auto* t = root->get_item_by_name("type"); t) {
        const char* ts = t->get_string_value();
        if (!ts || std::strcmp(ts, "layer") != 0) return false;
        layerObj = root->get_item_by_name("layer");
    } else if (root->get_item_by_name("name")) {
        layerObj = root;  // bare layer
    }
    if (!layerObj || !layerObj->is_object()) return false;

    Layer tmp;
    if (!parseLayer_(layerObj, tmp)) return false;

    // v2 files also carry the layer's 144 top-soft-key slots (+ sub-bank LEDs
    // and dynamic kinds). Parse them onto a scratch Config's layer 0 — the
    // parsers write into a Config, and Config is far too big for the stack
    // (Windows load crash, see load()).
    // A v1 file says NOTHING about the soft-keys, so it must leave the target
    // layer's alone; an EMPTY v2 array means "this layer has none" and must
    // clear them. Hence the presence check rather than a count check.
    const bool hasSoftKeys =
        root->get_item_by_name("user_quicks")     != nullptr
     || root->get_item_by_name("sub_bank_leds")   != nullptr
     || root->get_item_by_name("sub_bank_dynamic") != nullptr;
    std::unique_ptr<Config> quicksPtr;
    if (hasSoftKeys) {
        quicksPtr = std::make_unique<Config>();
        parseUserQuicks_(root, *quicksPtr, /*forceLayer*/ 0);
        parseSubBankLeds_(root, *quicksPtr, /*forceLayer*/ 0);
        parseSubBankDynamic_(root, *quicksPtr, /*forceLayer*/ 0);
    }

    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        g_cfg.layers[layer] = std::move(tmp);
        if (quicksPtr)
            g_cfg.userQuicks[layer] = std::move(quicksPtr->userQuicks[0]);
        ensureConfigDir_();
        writeFile_(configPath_(), serialize(g_cfg));
        g_bindingsGen.fetch_add(1, std::memory_order_relaxed);
    }
    return true;
}

// ---- UC1-only bindings export / import ----------------------------------
// The UC1 has no user-facing layer concept, so its Save/Load operates on
// just the five UC1 controls of one layer (the active layer in practice).
// The file is a small {"type":"uc1","bindings":{…}} container that reuses
// the per-binding serialiser; import replaces only the UC1 controls in the
// target layer, leaving UF8 bindings and every other layer untouched.
static bool isUc1Id_(ButtonId id)
{
    return id == ButtonId::Uc1Encoder1 || id == ButtonId::Uc1Encoder2
        || id == ButtonId::Uc1Encoder2Push || id == ButtonId::Uc1Magnifier
        || id == ButtonId::Uc1Btn360;
}

bool exportUc1To(int layer, const std::string& path)
{
    if (layer < 0 || layer > 2) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    const Layer& L = g_cfg.layers[layer];
    std::ostringstream os;
    os << "{\n  \"version\": 1,\n  \"type\": \"uc1\",\n  \"bindings\": {";
    bool first = true;
    // Stable order, same reasoning as serializeLayerBody_.
    for (const auto& e : kNames) {
        if (!isUc1Id_(e.id) || !e.name || !*e.name) continue;
        const auto it = L.bindings.find(e.id);
        if (it == L.bindings.end()) continue;
        if (!first) os << ",";
        first = false;
        os << "\n    \"" << e.name << "\": {";
        serializeBindingBody_(it->second, os);
        os << "}";
    }
    if (!first) os << "\n  ";
    os << "}\n}\n";
    return writeFile_(path, os.str());
}

bool importUc1From(int layer, const std::string& path)
{
    if (layer < 0 || layer > 2) return false;
    std::string contents;
    if (!readFile_(path, contents) || contents.empty()) return false;

    wdl_json_parser p;
    wdl_json_element* root = p.parse(contents.c_str(),
                                     static_cast<int>(contents.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) return false;

    auto* t = root->get_item_by_name("type");
    const char* ts = t ? t->get_string_value() : nullptr;
    if (!ts || std::strcmp(ts, "uc1") != 0) return false;

    // parseLayer_ reads the "bindings" child of the passed object, so the
    // root container (which holds "bindings" directly) works as-is.
    Layer tmp;
    if (!parseLayer_(root, tmp)) return false;

    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        Layer& L = g_cfg.layers[layer];
        for (ButtonId id : { ButtonId::Uc1Encoder1, ButtonId::Uc1Encoder2,
                             ButtonId::Uc1Encoder2Push, ButtonId::Uc1Magnifier,
                             ButtonId::Uc1Btn360 }) {
            L.bindings.erase(id);
            auto it = tmp.bindings.find(id);
            if (it != tmp.bindings.end()) L.bindings[id] = it->second;
        }
        ensureConfigDir_();
        writeFile_(configPath_(), serialize(g_cfg));
        g_bindingsGen.fetch_add(1, std::memory_order_relaxed);
    }
    return true;
}

const Config& get()
{
    return g_cfg;
}

namespace {

// ---- MIDI output dispatch ------------------------------------------------
//
// What is decided here: the status byte, the two data bytes, and which device
// name the binding asked for. HOW a message reaches a port is the host's, and
// the reason Rea-Sixty's host does it the way it does — StuffMIDIMessage rather
// than CreateMIDIOutput, after Frank's UFX+ enumerated but would not open on
// 2026-05-14 — is written at that lambda in main.cpp, beside the code it
// explains.

// Build the MIDI status byte for the binding's MidiMsgType + channel
// (1..16). Returns -1 on invalid input. Program Change is single-data-
// byte and uses only midiData1 (the program number); midiData2 is
// ignored at dispatch.
int midiStatusByte_(int msgType, int channel1Based)
{
    if (channel1Based < 1 || channel1Based > 16) return -1;
    const uint8_t chBits = static_cast<uint8_t>(channel1Based - 1);
    switch (static_cast<MidiMsgType>(msgType)) {
        case MidiMsgType::NoteOn:        return 0x90 | chBits;
        case MidiMsgType::NoteOff:       return 0x80 | chBits;
        case MidiMsgType::ControlChange: return 0xB0 | chBits;
        case MidiMsgType::ProgramChange: return 0xC0 | chBits;
    }
    return -1;
}

void dispatchMidi_(const ActionStep& a)
{
    const int status = midiStatusByte_(a.midiMsgType, a.midiChannel);
    if (status < 0) return;
    const int d1 = std::clamp(a.midiData1, 0, 127);
    const bool isPC = (static_cast<MidiMsgType>(a.midiMsgType)
                       == MidiMsgType::ProgramChange);
    // Program Change has only one data byte; force d2=0 so we don't
    // send stray velocity-shaped trailing bytes.
    const int d2 = isPC ? 0 : std::clamp(a.midiData2, 0, 127);

    // ⇨ The enumeration and the "device is gone" log live in the host: which
    // outputs exist is the one part of this that is not ours to know.
    if (host().sendMidi) host().sendMidi(status, d1, d2, a.midiDevice);
}

// Keyboard-macro chords queued for main-thread delivery. runStep_ runs on the
// libusb input thread (single-step slots) or the main thread (chain steps via
// tickPending); SWELL window messages must be posted on the main thread, so a
// Keyboard step parks its chords here and tickPending() drains + sends those
// whose fireAt has elapsed. A macro = several entries each with a pre-delay, so
// they carry a scheduled time, not just a chord. Frank 2026-06-29.
struct PendingKey {
    std::chrono::steady_clock::time_point fireAt;
    keymacro::KeyChord                    chord;
};
std::mutex               g_keyMutex;
std::vector<PendingKey>  g_pendingKeys;

void runStep_(const ActionStep& a, bool firing, bool pressed)
{
    switch (a.type) {
        case ActionType::Noop:
            break;
        case ActionType::Reaper: {
            // Named commands (ReaScripts, custom actions) are stored as
            // "_RS<hash>" / "_<name>" — atoi would yield 0. Resolve via
            // NamedCommandLookup so script bindings dispatch correctly.
            int actionId = 0;
            if (!a.action.empty() && a.action[0] == '_') {
                actionId = host().namedCommand ? host().namedCommand(a.action.c_str()) : 0;
            } else {
                actionId = std::atoi(a.action.c_str());
            }
            if (actionId <= 0) break;
            // Inactive-edge gate: REAPER actions fire only on the press
            // edge (firing=true) by default. Behavior::Hold sends
            // firing=true on BOTH press and release (engine forces it),
            // so Hold-bindings naturally fire the action twice per press
            // — perfect for "active while held" toggles. For non-Hold
            // bindings (Momentary / Toggle) the user opts in to the
            // double-fire via ActionStep::fireOnInactive.
            //
            // The earlier "auto-fire on toggle" heuristic (Frank
            // 2026-05-07) overrode the user's Behavior choice and
            // collapsed Momentary toggles to a no-op (ON+OFF on a
            // single press) — Frank 2026-05-08, removed.
            if (!firing && !a.fireOnInactive) break;
            // Another section is the host's to run; the sentinel below is
            // Main_OnCommand, where this number means a different action.
            if (a.section != kActionSectionMain) {
                if (host().runSectionAction) host().runSectionAction(a.section, actionId);
                break;
            }
            auto it = g_builtins.find("__reaper_action__");
            if (it != g_builtins.end() && it->second.run) {
                it->second.run(true, pressed, actionId);
            }
            break;
        }
        case ActionType::Keyboard: {
            // Fire on the press edge only (like MIDI). The action string is a
            // self-contained macro: a list of (pre-delay ms, chord) entries.
            // Schedule each entry at the cumulative delay from now; tickPending
            // sends them on the main thread as their times elapse (SWELL window
            // messages can't go out from the input thread). Frank 2026-06-29.
            if (!firing) break;
            const auto entries = keymacro::parseMacro(a.action);
            const auto base = std::chrono::steady_clock::now();
            int cum = 0;
            std::lock_guard<std::mutex> lk(g_keyMutex);
            for (const auto& e : entries) {
                cum += (e.delayMs < 0 ? 0 : e.delayMs);
                keymacro::KeyChord kc;
                if (!keymacro::parseChord(e.chord, kc)) continue;   // skip invalid
                g_pendingKeys.push_back(
                    { base + std::chrono::milliseconds(cum), kc });
            }
            break;
        }
        case ActionType::Builtin: {
            auto it = g_builtins.find(a.action);
            if (it != g_builtins.end()) {
                // Step-aware handlers get the full ActionStep so they
                // can read stepValue / wrap / label — used by the
                // stepped-builtin family (fx_param_inc / fx_param_dec).
                // Plain handlers stay on the legacy `param`-only path.
                if (it->second.runWithStep) {
                    it->second.runWithStep(firing, pressed, a);
                    break;
                }
                if (it->second.run) {
                    it->second.run(firing, pressed, a.param);
                    break;
                }
            }
            if (firing) {
                // Diagnostic: an action name references a builtin that
                // isn't registered. Usually means a stale dead-builtin
                // reference (e.g. quick_select_3 in a not-fully-migrated
                // config) that dispatch silently no-op'd. Logging once
                // per firing gives a paper trail for "press did nothing"
                // bug reports.
                if (FILE* lg = std::fopen(uf8::logPath("rea_sixty.log").c_str(), "a")) {
                    std::fprintf(lg,
                        "[dispatch] unknown builtin action='%s' (firing press); "
                        "config may need re-migration or rebind\n",
                        a.action.c_str());
                    std::fclose(lg);
                }
            }
            break;
        }
        case ActionType::Midi: {
            // Fire on the press edge only. Note Off as a message type
            // is a deliberate user choice (separate option in the
            // editor); we don't auto-pair a Note Off with a preceding
            // Note On. For paired note-on/note-off behaviour the user
            // can build a multi-step chain (Note On step + Note Off
            // step with a wait_ms) in the editor.
            if (!firing) break;
            dispatchMidi_(a);
            break;
        }
    }
}

// Pending multi-step chain. Held in g_pendingChains until each step's
// `fireAt` elapses on the main-thread timer drain. Single-step chains
// short-circuit in runSlot_ and never sit on the queue.
struct PendingChain {
    ActionSlot                            snapshot;
    int                                   nextStepIdx;
    bool                                  firing;
    bool                                  pressed;
    std::chrono::steady_clock::time_point fireAt;
};

std::mutex                 g_pendingMutex;
std::vector<PendingChain>  g_pendingChains;

// Run a slot's chain. Single-step slots fire synchronously (preserving
// the legacy zero-latency path); multi-step chains run step 0 inline
// and queue the rest for tickPending_ to drain on the main thread.
void runSlot_(const ActionSlot& slot, bool firing, bool pressed)
{
    const int n = stepCount(slot);
    if (n <= 1) {
        runStep_(static_cast<const ActionStep&>(slot), firing, pressed);
        return;
    }
    runStep_(stepAt(slot, 0), firing, pressed);
    // Queue the remaining steps for the main-thread tick. Both the firing
    // (press) and inactive (release) edges schedule the chain — runStep_
    // gates per-step what actually happens on inactive (REAPER toggles
    // re-fire automatically; one-shot REAPER actions opt-in via
    // ActionStep::fireOnInactive; builtins follow their own firing
    // semantics). Earlier this short-circuited on !firing, which left
    // multi-step REAPER bindings with their second-step action unreached
    // on release — Frank 2026-05-07.
    const int wait0 = slot.wait_ms < 0 ? 0 : slot.wait_ms;
    PendingChain pc;
    pc.snapshot    = slot;
    pc.nextStepIdx = 1;
    pc.firing      = firing;
    pc.pressed     = pressed;
    pc.fireAt      = std::chrono::steady_clock::now()
                   + std::chrono::milliseconds(wait0);
    std::lock_guard<std::mutex> lk(g_pendingMutex);
    g_pendingChains.push_back(std::move(pc));
}

} // namespace

void tickPending()
{
    const auto now = std::chrono::steady_clock::now();
    std::vector<PendingChain> ready;
    {
        std::lock_guard<std::mutex> lk(g_pendingMutex);
        for (auto it = g_pendingChains.begin(); it != g_pendingChains.end(); ) {
            if (it->fireAt <= now) {
                ready.push_back(std::move(*it));
                it = g_pendingChains.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto& pc : ready) {
        const int n = stepCount(pc.snapshot);
        if (pc.nextStepIdx < 0 || pc.nextStepIdx >= n) continue;
        const ActionStep& st = stepAt(pc.snapshot, pc.nextStepIdx);
        runStep_(st, pc.firing, pc.pressed);
        const int next = pc.nextStepIdx + 1;
        if (next < n) {
            const int wait = st.wait_ms < 0 ? 0 : st.wait_ms;
            pc.nextStepIdx = next;
            pc.fireAt      = std::chrono::steady_clock::now()
                           + std::chrono::milliseconds(wait);
            std::lock_guard<std::mutex> lk(g_pendingMutex);
            g_pendingChains.push_back(std::move(pc));
        }
    }

    // Deliver keyboard-macro chords whose scheduled time has elapsed; keep the
    // rest queued (a macro's later entries fire on subsequent ticks per their
    // delays). Sending here keeps SWELL messages on the main thread. See
    // g_pendingKeys.
    std::vector<keymacro::KeyChord> dueKeys;
    {
        std::lock_guard<std::mutex> lk(g_keyMutex);
        const auto kn = std::chrono::steady_clock::now();
        std::vector<PendingKey> keep;
        keep.reserve(g_pendingKeys.size());
        for (auto& pk : g_pendingKeys) {
            if (pk.fireAt <= kn) dueKeys.push_back(pk.chord);
            else                 keep.push_back(pk);
        }
        g_pendingKeys.swap(keep);
    }
    for (const auto& ch : dueKeys) (host().sendKeyChord ? host().sendKeyChord(ch) : void());
}

void effectiveLedActive(const Binding& bd, const ActionSlot& slot,
                        uint8_t (&rgb)[3], Brightness& bri)
{
    if (slot.led.hasActive) {
        rgb[0] = slot.led.color[0];
        rgb[1] = slot.led.color[1];
        rgb[2] = slot.led.color[2];
        bri    = slot.led.brightness;
    } else {
        rgb[0] = bd.color[0];
        rgb[1] = bd.color[1];
        rgb[2] = bd.color[2];
        bri    = bd.brightness;
    }
}

void effectiveLedInactive(const Binding& bd, const ActionSlot& slot,
                          uint8_t (&rgb)[3], Brightness& bri)
{
    if (slot.led.hasInactive) {
        rgb[0] = slot.led.inactiveColor[0];
        rgb[1] = slot.led.inactiveColor[1];
        rgb[2] = slot.led.inactiveColor[2];
        bri    = slot.led.inactiveBrightness;
    } else {
        rgb[0] = bd.inactiveColor[0];
        rgb[1] = bd.inactiveColor[1];
        rgb[2] = bd.inactiveColor[2];
        bri    = bd.inactiveBrightness;
    }
}

void setModifierHeld(Modifier m, bool held)
{
    switch (m) {
        case Modifier::Shift: g_modShiftHeld.store(held); break;
        case Modifier::Cmd:   g_modCmdHeld.store(held);   break;
        case Modifier::Ctrl:  g_modCtrlHeld.store(held);  break;
        case Modifier::Plain: break;  // no state to set
    }
}

void setKeyboardShiftHeld(bool held) { g_modShiftKbHeld.store(held); }
void setKeyboardCmdHeld  (bool held) { g_modCmdKbHeld  .store(held); }
void setKeyboardCtrlHeld (bool held) { g_modCtrlKbHeld .store(held); }

namespace {
// Shift double-click latch. A second press within kShiftDoubleClickMs of
// the previous release latches Shift on — it then stays active until the
// next press, which clears the latch. Single press+release is plain
// momentary (Shift held only while finger's on the button), so the user
// can either "hold for a sec" or "double-click to keep on".
constexpr int64_t kShiftDoubleClickMs = 400;
std::atomic<bool>    g_shiftLatched{false};
std::atomic<int64_t> g_shiftLastReleaseMs{0};
std::atomic<bool>    g_shiftDoubleClickArmed{false};
// The surface's SHIFT as mod_shift last set it, keyboard not included: the
// builtin's lamp state. The host's mirror, when it has one, follows it.
std::atomic<bool>    g_surfaceShift{false};
std::atomic<bool>*   g_shiftMirror = nullptr;

void setSurfaceShift(bool v)
{
    g_surfaceShift.store(v);
    if (g_shiftMirror) g_shiftMirror->store(v);
}
} // namespace

void registerModifierBuiltins(std::atomic<bool>* shiftMirror)
{
    g_shiftMirror = shiftMirror;

    // Modifier builtins. `param` selects mode:
    //   0 = Momentary  → modifier active while button is held
    //   1 = Toggle     → press flips active state, second press releases
    // Each handler publishes the resulting state into Bindings so
    // dispatch() can snapshot the active modifier at press-edge of any
    // other button.
    //
    // mod_shift (only) wires in extra atomics that turn Momentary into
    // "momentary OR double-click-latch": a 2nd press within
    // kShiftDoubleClickMs of the previous release latches Shift on
    // instead of releasing it; the next press clears the latch and
    // turns Shift off. Cmd/Ctrl stay pure momentary.
    auto modHandler = [](Modifier m) {
        return [m](bool /*firing*/, bool pressed, int param) {
            const bool toggleMode = (param == 1);
            if (toggleMode) {
                if (!pressed) return;   // press-edge only
                setModifierHeld(m, !modifierHeld(m));
                return;
            }
            // Plain momentary (Cmd / Ctrl).
            setModifierHeld(m, pressed);
        };
    };
    auto shiftHandler = [](bool /*firing*/, bool pressed, int param) {
        using namespace std::chrono;
        using M = Modifier;
        const bool toggleMode = (param == 1);
        if (toggleMode) {
            if (!pressed) return;
            const bool newState = !modifierHeld(M::Shift);
            setModifierHeld(M::Shift, newState);
            setSurfaceShift(newState);
            return;
        }
        const int64_t now = duration_cast<milliseconds>(
            steady_clock::now().time_since_epoch()).count();
        if (pressed) {
            if (g_shiftLatched.load()) {
                // Press while latched → clear latch + modifier off.
                // Reset the double-click window so the clearing press
                // doesn't accidentally start a fresh double-click.
                g_shiftLatched.store(false);
                g_shiftDoubleClickArmed.store(false);
                g_shiftLastReleaseMs.store(0);
                setModifierHeld(M::Shift, false);
                setSurfaceShift(false);
                return;
            }
            // Detect 2nd press of a double-click sequence.
            const int64_t lastRel = g_shiftLastReleaseMs.exchange(0);
            const bool isDoubleClick =
                lastRel > 0 && (now - lastRel) <= kShiftDoubleClickMs;
            g_shiftDoubleClickArmed.store(isDoubleClick);
            setModifierHeld(M::Shift, true);
            setSurfaceShift(true);
            return;
        }
        // Release.
        if (g_shiftDoubleClickArmed.exchange(false)) {
            // Release of the 2nd press → latch on, modifier stays held.
            g_shiftLatched.store(true);
            g_shiftLastReleaseMs.store(0);
            return;
        }
        setModifierHeld(M::Shift, false);
        setSurfaceShift(false);
        g_shiftLastReleaseMs.store(now);
    };
    registerBuiltin("mod_shift", BuiltinDescriptor{
        shiftHandler,
        [](int) { return g_surfaceShift.load(); },
        "Modifier: Shift / Fine (double-click latches)", true
    });
    registerBuiltin("mod_cmd", BuiltinDescriptor{
        modHandler(Modifier::Cmd),
        nullptr, "Modifier: Cmd", true
    });
    registerBuiltin("mod_ctrl", BuiltinDescriptor{
        modHandler(Modifier::Ctrl),
        nullptr, "Modifier: Ctrl", true
    });
    for (const char* n : { "mod_shift", "mod_cmd", "mod_ctrl" })
        setBuiltinKind(n, BuiltinKind::Edges);
}

bool modifierHeld(Modifier m)
{
    switch (m) {
        case Modifier::Shift: return g_modShiftHeld.load()
                                  || g_modShiftKbHeld.load();
        case Modifier::Cmd:   return g_modCmdHeld.load()
                                  || g_modCmdKbHeld.load();
        case Modifier::Ctrl:  return g_modCtrlHeld.load()
                                  || g_modCtrlKbHeld.load();
        case Modifier::Plain: return false;
    }
    return false;
}

Modifier currentModifierSnapshot()
{
    // Precedence Ctrl > Cmd > Shift > Plain. Most-specific-modifier-wins
    // matches typical keyboard-shortcut conventions; the editor will let
    // the user route Ctrl+Shift+button via the Ctrl slot only.
    if (g_modCtrlHeld.load()  || g_modCtrlKbHeld.load())  return Modifier::Ctrl;
    if (g_modCmdHeld.load()   || g_modCmdKbHeld.load())   return Modifier::Cmd;
    if (g_modShiftHeld.load() || g_modShiftKbHeld.load()) return Modifier::Shift;
    return Modifier::Plain;
}

// Soft-key banks only ever see Plain and Shift — see the header for why.
//
// ⚠ KEYBOARD SHIFT COUNTS, exactly like the FINE / SHIFT key. That is what
// "Keyboard Shift acts as Shift modifier" (Settings, Behaviour, Keyboard, ON by
// default) is FOR, and it holds for every modifier, not just for bindings.
// An audit called the resulting label switching a bug and I briefly cut the
// keyboard out of this path; Frank corrected it the same hour. The audit
// described a symptom correctly and diagnosed it wrongly — the switching is the
// feature working.
Modifier heldBankModifier()
{
    const Modifier m = currentModifierSnapshot();
    return (m == Modifier::Shift) ? Modifier::Shift : Modifier::Plain;
}

// -1 = nobody is pinning; otherwise the Settings editor's latched set. See the
// header. Written from the render thread, read from the USB input thread.
static std::atomic<int> g_bankModifierPin{-1};

// ⚠ THERE WAS A SECOND PIN HERE, g_bankModifierPinMenu, for the focused panel's
// bank menu, with an arbitration between the two. It went in on 2026-09-01 as a
// separate store — the editor republishes ITS answer on every frame the window
// draws, including -1, so a menu pin sharing this store was wiped within a frame
// of being set. Both the menu's Shift rows and the pin came out again on
// 2026-09-02, so the arbitration had nothing left to arbitrate.
// If a second writer to this ever comes back, it needs its own store for the
// reason above, not this one.

void setBankModifierPin(int mod)
{
    const bool valid = (mod == static_cast<int>(Modifier::Plain)
                     || mod == static_cast<int>(Modifier::Shift));
    g_bankModifierPin.store(valid ? mod : -1);
}

Modifier bankModifierSnapshot()
{
    const int pin = g_bankModifierPin.load();
    if (pin >= 0) return static_cast<Modifier>(pin);
    return heldBankModifier();
}


// Long-press slot resolution with PLAIN fallback. The arm records the
// modifier held AT PRESS, so a long-press whose action lives only in the
// Plain slot would resolve to an empty longPress[Shift] when the user
// holds SHIFT before pressing the button and fire nothing. Prefer the
// modifier-specific long slot; if it's empty, fall back to the Plain
// long slot — so a Plain-only long fires whatever modifier is held,
// regardless of press order ("machs wie uf8"). A modifier-specific long
// (e.g. FLIP longPress[Shift]=recv_this) is unaffected: its slot is
// non-empty, so no fallback happens. Short press is untouched — it still
// fires shortPress[m] for the held modifier.
static const ActionSlot& effectiveLongSlot_(const Binding& bd, int m)
{
    const ActionSlot& s = bd.longPress[m];
    if (!slotIsEmpty_(s)) return s;
    return bd.longPress[static_cast<int>(Modifier::Plain)];
}

// ⇨ AND FOR THE SHORT PRESS, on the global keys (dispatch). A modifier slot that
// does nothing hands the press to Plain, so Shift held or latched on FINE leaves
// PAGE paging (forum 28.10.2026: "paging doesn't work when in shift hold mode").
// Two holes it closes: a key WITH a long press fired shortPress[m] bare on a tap
// (the UF1's PAGE keys carry one from the factory), and the key without one
// fell back only on a slot of type None, not on one that is empty but typed or
// carries just a colour or label. Soft-key sets do NOT use this: a held set owns
// its keys even where it is empty (dispatchUserQuickSlot).
static int effectiveShortMod_(const Binding& bd, int m)
{
    if (m != static_cast<int>(Modifier::Plain) && slotIsEmpty_(bd.shortPress[m])
        && !slotIsEmpty_(bd.shortPress[static_cast<int>(Modifier::Plain)]))
        return static_cast<int>(Modifier::Plain);
    return m;
}

// Same Plain-fallback resolution for the double-press slot.
static const ActionSlot& effectiveDoubleSlot_(const Binding& bd, int m)
{
    const ActionSlot& s = bd.doublePress[m];
    if (!slotIsEmpty_(s)) return s;
    return bd.doublePress[static_cast<int>(Modifier::Plain)];
}

void armWakeSwallow()
{
    g_wakeSwallowUntilMs.store(steadyNowMs_() + kWakeSwallowMs);
}

// ⇨ DOES THE RELEASE FIRE? One answer for all three dispatch paths (dispatch,
// the user-Quick slots, the UF1 soft-key banks), which used to carry the same
// switch three times. Every behaviour fires on the press. Only Hold (the
// editor's "Press") fires on the release too, and only where the release means
// something (BuiltinKind): a Switch goes back, an Edges builtin reads it. A
// REAPER step keeps firing as before: whether it has a toggle state is REAPER's
// to say, and this runs on the surface thread, where REAPER may not be asked.
// Anything else, a one-shot or a choice, would run twice (Frank 2026-09-28).
namespace {
bool releaseMatters_(const ActionSlot& slot)
{
    const int n = stepCount(slot);
    for (int i = 0; i < n; ++i) {
        const ActionStep& st = stepAt(slot, i);
        if (st.type == ActionType::Reaper) return true;
        if (st.type != ActionType::Builtin) continue;
        const BuiltinKind k = builtinKind(st.action);
        if (k == BuiltinKind::Switch || k == BuiltinKind::Edges) return true;
    }
    return false;
}
bool firingFor_(Behavior b, const ActionSlot& slot, bool pressed)
{
    if (pressed) return true;
    return b == Behavior::Hold && releaseMatters_(slot);
}
} // namespace

// Defined with getQuickLayer further down; used by all three dispatch paths.
bool isLayerSelectorButton(ButtonId id);
int  applyLayerOption(int rawLayer, ButtonId id);

bool dispatch(ButtonId id, bool pressed)
{
    if (id == ButtonId::None) return false;

    // Woke the surface: this press and its release do nothing else. Reported as
    // handled so the caller does not fall through to the MCU passthrough.
    if (wakeSwallow_(id, pressed)) return true;

    Binding bd;
    int layer;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        layer = g_cfg.activeLayer;
        if (layer < 0 || layer > 2) layer = 0;
        // ⛔ THIS is where a binding picks its layer. dispatch and friends never
        // call getActiveLayer (they could not: it takes g_cfgMutex again), so the
        // option has to be applied here or it does nothing to the one thing it is
        // about. Layer-selector keys are exempt — see layerSelectorButton_.
        layer = applyLayerOption(layer, id);
        auto it = g_cfg.layers[layer].bindings.find(id);
        // Release-edge stuck-key guard: when the active layer changes
        // mid-hold (mixer-visibility auto-switch, manual layer flip,
        // SSL Strip Mode toggle, etc.), the release would otherwise
        // fire against the NEW layer's binding for this button — or
        // return early when the new layer has none. Both leave the
        // press-time binding (e.g. mod_shift) without its release,
        // and a Momentary modifier stays stuck "on" forever.
        //
        // Rule: on release, ALWAYS prefer the layer that recorded the
        // press for this button. g_pressStart / g_longPressStart keys
        // by (press-time-layer, button-id), so finding any entry
        // pinpoints which layer originally handled this press.
        // (Frank 2026-05-12: stuck Shift; first fix only covered the
        // "active layer has no binding" subcase, not the
        // "different binding on active layer" subcase that's actually
        // common with rebind-on-layer setups.)
        if (!pressed) {
            for (int L = 0; L < 3; ++L) {
                const uint32_t k = pressKey(L, id);
                bool tracked;
                {   // brief g_pressMx read; g_cfgMutex is the outer lock
                    std::lock_guard<std::mutex> lk(g_pressMx);
                    tracked = g_pressStart.find(k)     != g_pressStart.end()
                           || g_longPressStart.find(k) != g_longPressStart.end();
                }
                if (!tracked) continue;
                auto altIt = g_cfg.layers[L].bindings.find(id);
                if (altIt != g_cfg.layers[L].bindings.end()) {
                    it    = altIt;
                    layer = L;
                    break;
                }
            }
        }
        if (it == g_cfg.layers[layer].bindings.end()) return false;
        bd = it->second;   // copy under lock so the rest runs lock-free
    }

    // ── Double-press (additive, every behaviour) ────────────────────────
    // A 2nd press of THIS (layer, button) within kDoubleClickMs of the
    // previous press fires doublePress[mod] IN ADDITION to the normal
    // single-press handling below — the single press still fires; the
    // double is an EXTRA gesture (Frank 2026-08-03: select-then-open FX
    // chain is harmless). Independent of long-press (a binding can carry
    // both). Collect the slot under g_pressMx, fire after unlock —
    // runSlot_ can re-enter dispatch() on this input thread, and we never
    // hold g_pressMx across it. Only the press edge participates.
    if (pressed && bd.hasDoublePress) {
        const int  m = static_cast<int>(currentModifierSnapshot());
        ActionSlot dblToFire;   // stays empty unless a double actually landed
        {
            const uint32_t k = pressKey(layer, id);
            std::lock_guard<std::mutex> lk(g_pressMx);
            const auto now = std::chrono::steady_clock::now();
            auto it2 = g_lastPressAt.find(k);
            const bool isDouble = it2 != g_lastPressAt.end()
                               && (now - it2->second) <= kDoubleClickMs;
            if (isDouble) {
                const ActionSlot& ds = effectiveDoubleSlot_(bd, m);
                if (!slotIsEmpty_(ds)) dblToFire = ds;   // copy for firing
                g_lastPressAt.erase(k);   // reset so a triple-tap starts fresh
            } else {
                g_lastPressAt[k] = now;
            }
        }
        if (!slotIsEmpty_(dblToFire))
            runSlot_(dblToFire, /*firing*/ true, /*pressed*/ true);
    }

    // Long-press support (Momentary primary only). Defer the primary-
    // action fire until release-edge so we can choose between primary
    // and long-press based on the held duration. Modifier snapshot is
    // taken at PRESS time and re-used on release / threshold so the
    // press commits to a slot even if the user releases the modifier
    // mid-hold.
    const bool longPressArmed =
        bd.hasLongPress && bd.behavior == Behavior::Momentary;
    if (longPressArmed) {
        const uint32_t k = pressKey(layer, id);
        if (pressed) {
            const Modifier mod = currentModifierSnapshot();
            const int      m   = static_cast<int>(mod);
            std::lock_guard<std::mutex> lk(g_pressMx);
            PressRecord rec;
            rec.start = std::chrono::steady_clock::now();
            rec.mod   = mod;
            // Arm the threshold timer only when the EFFECTIVE long slot
            // (modifier-specific, else Plain fallback) is a real action —
            // otherwise a long hold does nothing anyway and we don't want
            // the timer to steal the release-edge short fire.
            const ActionSlot& ls = effectiveLongSlot_(bd, m);
            if (!slotIsEmpty_(ls)) {
                rec.longArmed = true;
                rec.longSlot  = ls;
                rec.id        = id;
            }
            g_pressStart[k] = std::move(rec);
        } else {
            // Pull the record out under the lock, then fire after unlock.
            bool                                  have  = false;
            bool                                  fired = false;
            bool                                  cancelled = false;
            std::chrono::steady_clock::duration   held{};
            int                                   m     = 0;
            {
                std::lock_guard<std::mutex> lk(g_pressMx);
                auto it = g_pressStart.find(k);
                if (it != g_pressStart.end()) {
                    have  = true;
                    fired = it->second.longFired;
                    cancelled = it->second.longCancelled;
                    held  = std::chrono::steady_clock::now() - it->second.start;
                    m     = static_cast<int>(it->second.mod);
                    g_pressStart.erase(it);
                }
            }
            // If the threshold timer already fired the long slot, the
            // release edge only cleans up — never re-fire short or long.
            if (have && !fired) {
                if (held >= kLongPressThreshold && cancelled) {
                    // cancelLongPress: a long hold does nothing at all.
                } else if (held >= kLongPressThreshold) {
                    // Fallback: timer normally beats us here, but a fast
                    // release right at the threshold can still land first.
                    // Same Plain-fallback resolution as the arm.
                    const ActionSlot& ls = effectiveLongSlot_(bd, m);
                    runSlot_(ls, /*firing*/ true, /*pressed*/ false);
                    // Tag lastFired with the long-press marker (high bit)
                    // so the LED resolver reads from longPress[m] rather
                    // than shortPress[m]. Without this, a long-press
                    // action that toggles state ON (e.g. send_this) would
                    // render the LED via shortPress's LedOverride and
                    // ignore the user's per-long-press colour choice.
                    if (!slotIsEmpty_(ls)) {
                        const auto idx = static_cast<size_t>(id);
                        if (idx < kLastFiredModSize) {
                            g_lastFiredMod[idx].store(
                                static_cast<uint8_t>(m | 0x80),
                                std::memory_order_relaxed);
                        }
                    }
                } else {
                    // Pre-threshold TAP: short, with the Plain fallback.
                    const int sm = effectiveShortMod_(bd, m);
                    runSlot_(bd.shortPress[sm],
                               /*firing*/ true, /*pressed*/ false);
                    if (bd.shortPress[sm].type != ActionType::Noop) {
                        const auto idx = static_cast<size_t>(id);
                        if (idx < kLastFiredModSize) {
                            g_lastFiredMod[idx].store(
                                static_cast<uint8_t>(sm),
                                std::memory_order_relaxed);
                        }
                    }
                }
            }
        }
        return true;
    }

    // Standard (no long-press) path — fire per behavior. Modifier slot
    // is selected at the press edge and re-used for the release edge so
    // a binding's release matches its press even if the user dropped
    // the modifier between. All three behaviours honour the modifier
    // now (Toggle and Hold used to fall back to Plain — Frank
    // 2026-05-06: Shift+Press should fire the Shift slot regardless
    // of the binding's behaviour).
    int slotIdx = static_cast<int>(Modifier::Plain);
    if (bd.behavior == Behavior::Momentary || bd.behavior == Behavior::Hold) {
        const uint32_t k = pressKey(layer, id);
        // No runSlot_ inside this block, so holding g_pressMx is safe.
        // This record is for modifier-slot matching only (longArmed stays
        // false); the Toggle/Hold long-press timer lives in g_longPressStart.
        std::lock_guard<std::mutex> lk(g_pressMx);
        if (pressed) {
            PressRecord rec;
            rec.start = std::chrono::steady_clock::now();
            rec.mod   = currentModifierSnapshot();
            g_pressStart[k] = std::move(rec);
            slotIdx = static_cast<int>(g_pressStart[k].mod);
        } else {
            auto it = g_pressStart.find(k);
            if (it != g_pressStart.end()) {
                slotIdx = static_cast<int>(it->second.mod);
                g_pressStart.erase(it);
            }
        }
    } else {  // Behavior::Toggle — fires only on press-edge, uses live mod.
        if (pressed) slotIdx = static_cast<int>(currentModifierSnapshot());
    }
    // Empty-slot fallback: a Hold-bound modifier button (mod_shift on Fine)
    // sees its own held state in currentModifierSnapshot(), selects the
    // (empty) Shift slot, and the release handler never fires — leaving
    // the modifier stuck permanently. Fall back to Plain so both press
    // and release edges always reach the handler. "Empty" is slotIsEmpty_,
    // the same test the long and double press use: a slot that is typed but
    // has no action, or only a colour or label, does nothing either.
    slotIdx = effectiveShortMod_(bd, slotIdx);
    const auto& slot = bd.shortPress[slotIdx];
    const bool firing = firingFor_(bd.behavior, slot, pressed);
    if (firing && slot.type != ActionType::Noop) {
        // Remember which modifier slot this button last actually fired
        // — main.cpp's LED pusher reads this so the active-state
        // colour matches the slot whose action is engaged. Without it,
        // a Shift+press fired the Shift slot's action but the LED kept
        // showing the Plain slot's active colour after release.
        const auto idx = static_cast<size_t>(id);
        if (idx < kLastFiredModSize) {
            g_lastFiredMod[idx].store(static_cast<uint8_t>(slotIdx),
                                       std::memory_order_relaxed);
        }
    }
    runSlot_(slot, firing, pressed);

    // Long-press additive fire for Toggle / Hold. Primary already fired in
    // the standard path above; this fires the long-press slot on release
    // if held >= threshold. Momentary's defer-and-choose semantics is
    // handled in the longPressArmed branch up top and never reaches here.
    if (bd.hasLongPress && bd.behavior != Behavior::Momentary) {
        const uint32_t k = pressKey(layer, id);
        if (pressed) {
            const int m = slotIdx;
            std::lock_guard<std::mutex> lk(g_pressMx);
            PressRecord rec;
            rec.start = std::chrono::steady_clock::now();
            rec.mod   = static_cast<Modifier>(slotIdx);
            // Arm the threshold timer only for a real EFFECTIVE long slot
            // (modifier-specific, else Plain fallback).
            const ActionSlot& ls = effectiveLongSlot_(bd, m);
            if (!slotIsEmpty_(ls)) {
                rec.longArmed = true;
                rec.longSlot  = ls;
                rec.id        = id;
            }
            g_longPressStart[k] = std::move(rec);
        } else {
            bool                                have  = false;
            bool                                fired = false;
            bool                                cancelled = false;
            std::chrono::steady_clock::duration held{};
            int                                 m     = 0;
            {
                std::lock_guard<std::mutex> lk(g_pressMx);
                auto lit = g_longPressStart.find(k);
                if (lit != g_longPressStart.end()) {
                    have  = true;
                    fired = lit->second.longFired;
                    cancelled = lit->second.longCancelled;
                    held  = std::chrono::steady_clock::now() - lit->second.start;
                    m     = static_cast<int>(lit->second.mod);
                    g_longPressStart.erase(lit);
                }
            }
            // Skip if the threshold timer already fired the additive long.
            const ActionSlot& ls = effectiveLongSlot_(bd, m);
            if (have && !fired && !cancelled
                && held >= kLongPressThreshold
                && !slotIsEmpty_(ls))
            {
                // Fallback for a release landing right at the threshold.
                runSlot_(ls, /*firing*/ true, /*pressed*/ false);
                // Tag lastFired with the long-press marker so the LED
                // resolver picks up the long-press slot's LedOverride.
                const auto idx = static_cast<size_t>(id);
                if (idx < kLastFiredModSize) {
                    g_lastFiredMod[idx].store(
                        static_cast<uint8_t>(m | 0x80),
                        std::memory_order_relaxed);
                }
            }
        }
    }

    return true;
}

// Fire a button's short / double slot on demand — resolve the active
// layer's binding for `id`, pick the current-modifier slot (Plain
// fallback), run it if non-empty. No press-timing, no g_pressStart / LED
// bookkeeping: the caller (UF8 per-strip SEL) owns its own per-strip
// double-tap detection, since the shared ButtonId::Uf8Select can't ride
// dispatch()'s per-(layer,button) timer without false-doubling across
// strips. Worker-thread-safe (runSlot_'s builtins defer the REAPER API).
static bool fireResolvedSlot_(ButtonId id, bool wantDouble)
{
    if (id == ButtonId::None) return false;
    Binding bd;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        int layer = g_cfg.activeLayer;
        if (layer < 0 || layer > 2) layer = 0;
        layer = applyLayerOption(layer, id);
        auto it = g_cfg.layers[layer].bindings.find(id);
        if (it == g_cfg.layers[layer].bindings.end()) return false;
        bd = it->second;
    }
    const int m = static_cast<int>(currentModifierSnapshot());
    const ActionSlot& s = wantDouble ? effectiveDoubleSlot_(bd, m)
                                     : (!slotIsEmpty_(bd.shortPress[m])
                                            ? bd.shortPress[m]
                                            : bd.shortPress[
                                                static_cast<int>(Modifier::Plain)]);
    if (slotIsEmpty_(s)) return false;
    runSlot_(s, /*firing*/ true, /*pressed*/ true);
    return true;
}

bool fireShortPress(ButtonId id)  { return fireResolvedSlot_(id, false); }
bool fireDoublePress(ButtonId id) { return fireResolvedSlot_(id, true);  }

// Disarm a long press that dispatch() just armed for `id`, so the threshold
// never fires it. The UF1 SEL in REC / REC+MON: SEL arms there, and the UF8
// SELs do not even start their long-press timer in those modes (Frank
// 2026-09-30). The release then fires the (empty) short slot as usual.
void cancelLongPress(ButtonId id)
{
    std::lock_guard<std::mutex> lk(g_pressMx);
    // ⛔ Both flags: the threshold timer asks longArmed, but each release path
    // has its own fallback that fires the long slot for a hold past the
    // threshold, armed or not (found by test_press_mode, 2026-09-30).
    for (auto& kv : g_pressStart)
        if (kv.second.id == id) { kv.second.longArmed = false; kv.second.longCancelled = true; }
    for (auto& kv : g_longPressStart)
        if (kv.second.id == id) { kv.second.longArmed = false; kv.second.longCancelled = true; }
}

// The UF8 per-strip SEL owns its long-press timer too (one shared id, eight
// strips), so it fires the long slot itself at the threshold. Modifier slot
// with Plain fallback, like the short press. Off (hasLongPress false) or empty
// = nothing.
bool fireLongPress(ButtonId id)
{
    if (id == ButtonId::None) return false;
    Binding bd;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        int layer = g_cfg.activeLayer;
        if (layer < 0 || layer > 2) layer = 0;
        layer = applyLayerOption(layer, id);
        auto it = g_cfg.layers[layer].bindings.find(id);
        if (it == g_cfg.layers[layer].bindings.end()) return false;
        bd = it->second;
    }
    if (!bd.hasLongPress) return false;
    const int m = static_cast<int>(currentModifierSnapshot());
    const ActionSlot& s = !slotIsEmpty_(bd.longPress[m])
        ? bd.longPress[m] : bd.longPress[static_cast<int>(Modifier::Plain)];
    if (slotIsEmpty_(s)) return false;
    runSlot_(s, /*firing*/ true, /*pressed*/ true);
    return true;
}

// Fire any armed long-press the moment it crosses the 0.5 s threshold,
// WHILE the button is still held — instead of waiting for the release
// edge. The UF1 sometimes drops or reorders the button-release event, so
// a release-edge long-press could be lost entirely; firing at the
// threshold removes all release-timing dependence. Runs on the MAIN
// thread from onTimer (~30 Hz), so worst-case latency past 500 ms is one
// tick (~33 ms) — imperceptible. Collect under g_pressMx, fire after
// unlocking: runSlot_ can re-enter dispatch on an input thread, and we
// must never hold g_pressMx across it. Applies to every surface (UF8 /
// UC1 / UF1) and every press-timer keyspace (real bindings, user-quick
// slots, UF1 soft-bank slots) because they all share these two maps.
void tickLongPressThreshold()
{
    std::vector<std::tuple<ActionSlot, ButtonId, Modifier>> toFire;
    {
        std::lock_guard<std::mutex> lk(g_pressMx);
        const auto now = std::chrono::steady_clock::now();
        // Erster Schuss bei der Schwelle, danach im Abstand des Slots, solange
        // die Taste haengt (Rapid Fire). Ohne `repeat` bleibt es beim einen.
        auto fireDue = [&](PressRecord& rec) {
            if (!rec.longArmed) return false;
            if (!rec.longFired) return now - rec.start >= kLongPressThreshold;
            if (!rec.longSlot.repeat) return false;
            return now >= rec.nextFire;
        };
        auto arm = [&](PressRecord& rec) {
            rec.longFired = true;
            rec.nextFire  = now + std::chrono::milliseconds(
                std::clamp<int>(rec.longSlot.repeatMs, kRepeatMsMin, kRepeatMsMax));
        };
        for (auto& [k, rec] : g_pressStart) {
            (void)k;
            if (fireDue(rec)) {
                arm(rec);
                toFire.push_back({rec.longSlot, rec.id, rec.mod});
            }
        }
        for (auto& [k, rec] : g_longPressStart) {
            (void)k;
            if (fireDue(rec)) {
                arm(rec);
                toFire.push_back({rec.longSlot, rec.id, rec.mod});
            }
        }
    }
    for (auto& [slot, id, mod] : toFire) {
        runSlot_(slot, /*firing*/ true, /*pressed*/ false);
        const auto idx = static_cast<size_t>(id);
        if (idx < kLastFiredModSize) {
            g_lastFiredMod[idx].store(
                static_cast<uint8_t>(static_cast<int>(mod) | 0x80),
                std::memory_order_relaxed);
        }
    }
}

// ⇨ TWO QUESTIONS, ONE LAYER KEY. getActiveLayer answers "which layer do
// bindings resolve against", getQuickLayer answers "which Quick and soft-key
// group is the surface in". They are the same number until the user turns on
// "Layers switch Quicks only", and then the whole surface keeps Layer 1's
// bindings while LAYER 1/2/3 still group the Quicks and their banks.
// Frank 2026-09-08: some people want three surfaces, some want one surface
// with three sets of banks, and both are reasonable.
// ⛔ Everything that reads a BINDING keeps calling getActiveLayer and needs no
// change. Everything that indexes g_activeQuick / g_activeSubBank /
// userQuicks, and the LAYER lamps and the schema ring, must call getQuickLayer.
std::atomic<bool> g_layersQuicksOnly{false};
// The CC layer the surface is on, -1 none (ccLayerActive below).
std::atomic<int>  g_ccActiveLayer{-1};

// ⇨ THE KEYS THAT ARE THE LAYER MECHANISM ITSELF. Under "Layers switch Quicks
// only" every other button keeps Layer 1's binding, but these must follow the
// layer the surface is on, because their bindings ARE how a layer's sets are
// reached: L2 Q1 is softkey_bank_4, L3 Q1 is softkey_bank_7, and so on. Send
// them to Layer 1 as well and the layer key selects a group you then cannot
// enter — Frank 2026-09-08: "dann kann ich auf L2+3 die Quicks nicht mehr
// wechseln." The sub-bank row is in for the same reason: it picks the page
// inside the engaged set.
// The rule itself, lock-free so the dispatch paths can use it while they hold
// g_cfgMutex and the LED paths can use it through layerForButton below.
int applyLayerOption(int rawLayer, ButtonId id)
{
    // A MIDI CC layer keeps a few keys for REAPER (Fine, the channel encoder and
    // its mode keys, the zoom pad, the automation row, FLIP, the layer keys, 360;
    // docs/midi-cc-layer-plan.md section 4). They resolve on Layer 1. The CC
    // layer's own keys never get here: onUf8Input takes them first.
    if (rawLayer >= 0 && rawLayer == g_ccActiveLayer.load()) return 0;
    if (!g_layersQuicksOnly.load()) return rawLayer;
    return isLayerSelectorButton(id) ? rawLayer : 0;
}

int layerForButton(ButtonId id)
{
    return applyLayerOption(getQuickLayer(), id);
}

bool isLayerSelectorButton(ButtonId id)
{
    switch (id) {
        case ButtonId::Quick1: case ButtonId::Quick2: case ButtonId::Quick3:
        case ButtonId::VPotBank:
        case ButtonId::SoftKey1Bank: case ButtonId::SoftKey2Bank:
        case ButtonId::SoftKey3Bank: case ButtonId::SoftKey4Bank:
        case ButtonId::SoftKey5Bank:
            return true;
        default:
            return false;
    }
}

int getQuickLayer()
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    int n = g_cfg.activeLayer;
    if (n < 0 || n > 2) n = 0;
    return n;
}

int getActiveLayer()
{
    if (g_layersQuicksOnly.load()) return 0;
    return getQuickLayer();
}

namespace {
// Factories all the mutators below funnel through. Caller must already
// hold g_cfgMutex.
void persistLocked_()
{
    ensureConfigDir_();
    writeFile_(configPath_(), serialize(g_cfg));
    g_bindingsGen.fetch_add(1, std::memory_order_relaxed);
}
}

Binding getBinding(int layer, ButtonId id)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (layer < 0 || layer > 2) return {};
    auto it = g_cfg.layers[layer].bindings.find(id);
    if (it == g_cfg.layers[layer].bindings.end()) return {};
    return it->second;
}

namespace {
// The ONE traversal behind findFirstBoundTo and findAllBoundTo. `cb` returns true
// to stop the walk. The caller holds g_cfgMutex.
// Order is deliberate and stable: the layer map in kNames declaration order (NOT
// the unordered bindings map, so the UI names the same control every time), then
// the UF8 soft-key store, then the UF1 soft-key banks.
void walkBoundTo_(const std::string& builtinName,
                  const std::function<bool(const BoundRef&)>& cb)
{
    auto matchStep = [&](const ActionStep& s) {
        return s.type == ActionType::Builtin && s.action == builtinName;
    };
    auto matchSlot = [&](const ActionSlot& slot) {
        if (matchStep(static_cast<const ActionStep&>(slot))) return true;
        for (const auto& extra : slot.extraSteps) {
            if (matchStep(extra)) return true;
        }
        return false;
    };
    auto emit = [&](int layer, ButtonId id, int m, bool longPress,
                    const char* where) {
        BoundRef r;
        r.layer     = layer;
        r.id        = id;
        r.mod       = static_cast<Modifier>(m);
        r.longPress = longPress;
        if (where) r.where = where;
        return cb(r);
    };

    for (int layer = 0; layer < 3; ++layer) {
        for (const auto& e : kNames) {
            auto it = g_cfg.layers[layer].bindings.find(e.id);
            if (it == g_cfg.layers[layer].bindings.end()) continue;
            const Binding& bd = it->second;
            for (int m = 0; m < kModifierCount; ++m) {
                if (matchSlot(bd.shortPress[m])
                    && emit(layer, e.id, m, false, nullptr)) return;
                if (bd.hasLongPress && matchSlot(bd.longPress[m])
                    && emit(layer, e.id, m, true, nullptr)) return;
            }
        }
    }

    // ---- Then the two soft-key stores -----------------------------------
    // Nothing here has a ButtonId, so a hit reports its coordinates instead.
    static const char* kSubBankNames[kSubBanksPerQuick] = {
        "V-POT", "Soft 1", "Soft 2", "Soft 3", "Soft 4", "Soft 5"
    };
    for (int layer = 0; layer < 3; ++layer) {
        for (int qi = 0; qi < kQuicksPerLayer; ++qi) {
            for (int bi = 0; bi < kSubBanksPerQuick; ++bi) {
                for (int si = 0; si < kSlotsPerSubBank; ++si) {
                    const Binding& bd = g_cfg.userQuicks[layer].quicks[qi]
                                            .subBanks[bi].slots[si];
                    for (int m = 0; m < kModifierCount; ++m) {
                        const bool isShort = matchSlot(bd.shortPress[m]);
                        if (!isShort
                            && !(bd.hasLongPress && matchSlot(bd.longPress[m])))
                            continue;
                        char buf[96];
                        snprintf(buf, sizeof(buf), "Q%d / %s / key %d",
                                      qi + 1, kSubBankNames[bi], si + 1);
                        if (emit(layer, ButtonId::None, m, !isShort, buf)) return;
                    }
                }
            }
        }
    }
    for (int b = 0; b < kUf1SoftBankStore; ++b) {
        for (int si = 0; si < kUf1SoftBankSlots; ++si) {
            const Binding& bd = g_cfg.uf1SoftBanks[b][si];
            for (int m = 0; m < kModifierCount; ++m) {
                const bool isShort = matchSlot(bd.shortPress[m]);
                if (!isShort
                    && !(bd.hasLongPress && matchSlot(bd.longPress[m])))
                    continue;
                char buf[96];
                if (const int set = uf1BankSideCarSet(b); set >= 0)
                    snprintf(buf, sizeof(buf), "UF1 %s side-car bank %d / key %d",
                             set == kUf1SideCarSetRme ? "RME" : "Item Volume",
                             b - uf1SideCarBankBase(set) + 1, si + 1);
                else
                    snprintf(buf, sizeof(buf), "UF1 bank %d / key %d",
                             b + 1, si + 1);
                if (emit(0, ButtonId::None, m, !isShort, buf)) return;
            }
        }
    }
}
}  // namespace

bool findFirstBoundTo(const std::string& builtinName,
                      int* layerOut, ButtonId* idOut, Modifier* modOut,
                      bool* longPressOut, std::string* softKeyWhereOut)
{
    if (builtinName.empty()) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    bool found = false;
    walkBoundTo_(builtinName, [&](const BoundRef& r) {
        if (layerOut)     *layerOut     = r.layer;
        if (idOut)        *idOut        = r.id;
        if (modOut)       *modOut       = r.mod;
        if (longPressOut) *longPressOut = r.longPress;
        // Only a soft-key hit carries a location; the layer-map path leaves the
        // caller's string untouched, exactly as it always did.
        if (softKeyWhereOut && r.id == ButtonId::None) *softKeyWhereOut = r.where;
        found = true;
        return true;                       // first hit wins — stop the walk
    });
    return found;
}

std::vector<BoundRef> findAllBoundTo(const std::string& builtinName)
{
    std::vector<BoundRef> out;
    if (builtinName.empty()) return out;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    walkBoundTo_(builtinName, [&](const BoundRef& r) {
        out.push_back(r);
        return false;                      // keep walking
    });
    return out;
}

bool hasBinding(int layer, ButtonId id)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (layer < 0 || layer > 2 || id == ButtonId::None) return false;
    return g_cfg.layers[layer].bindings.find(id)
        != g_cfg.layers[layer].bindings.end();
}

bool bindingHasAnyAction(const Binding& bd)
{
    for (int m = 0; m < kModifierCount; ++m) {
        if (bd.shortPress[m].type  != ActionType::Noop
         || !bd.shortPress[m].action.empty())  return true;
        if (bd.longPress[m].type   != ActionType::Noop
         || !bd.longPress[m].action.empty())   return true;
        if (bd.doublePress[m].type != ActionType::Noop
         || !bd.doublePress[m].action.empty()) return true;
    }
    return false;
}

void setBinding(int layer, ButtonId id, const Binding& bd)
{
    if (layer < 0 || layer > 2 || id == ButtonId::None) return;
    // No sanitize-on-write: the editor commits on every keystroke /
    // radio click, including the transient state right after the user
    // flips a slot's type to Builtin but before they pick an action.
    // Coercing Builtin-with-empty-action back to Noop here would
    // collapse the editor's "Native Action" view on the next frame
    // (radio button drops off, combo disappears). Dispatch already
    // no-ops empty-action Builtin slots (g_builtins.find("") returns
    // end()), so leaving them as-is is safe; the v5→v6 load-time
    // migration handles any legacy corrupt entries on disk.
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.layers[layer].bindings[id] = bd;
    // The one thing that IS coerced on write, for the reason in
    // enforceSslSoftKeySlotParam_: a top soft-key's ssl_softkey param is the
    // key's own position, so it can never be written to a foreign slot.
    if (id >= ButtonId::TopSoftKey1 && id <= ButtonId::TopSoftKey8) {
        const int i = static_cast<int>(id) - static_cast<int>(ButtonId::TopSoftKey1);
        auto& b = g_cfg.layers[layer].bindings[id];
        for (int m = 0; m < kModifierCount; ++m) {
            auto fix = [i](ActionSlot& s) {
                if (s.type == ActionType::Builtin && s.action == "ssl_softkey")
                    s.param = i;
            };
            fix(b.shortPress[m]);
            fix(b.longPress[m]);
            fix(b.doublePress[m]);
        }
    }
    persistLocked_();
}

void clearBinding(int layer, ButtonId id)
{
    if (layer < 0 || layer > 2 || id == ButtonId::None) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.layers[layer].bindings.erase(id);
    persistLocked_();
}

void resetBindingToDefault(int layer, ButtonId id)
{
    if (layer < 0 || layer > 2 || id == ButtonId::None) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    // Seed a throwaway factory config and copy out just this one
    // button's default. Heap-allocate — see load() for the
    // sizeof(Config) stack-overflow rationale (Windows).
    auto tmpPtr = std::make_unique<Config>();
    Config& tmp = *tmpPtr;
    seedFactoryDefaults_(tmp);
    auto& defMap = tmp.layers[layer].bindings;
    auto it = defMap.find(id);
    if (it != defMap.end()) {
        g_cfg.layers[layer].bindings[id] = it->second;
    } else {
        // No factory entry for this button → erase so it returns to
        // the "untouched" state (legacy MCU passthrough / table
        // default look), matching clearBinding.
        g_cfg.layers[layer].bindings.erase(id);
    }
    persistLocked_();
}

bool dispatchEncoder(ButtonId id, int stepDelta)
{
    if (id == ButtonId::None || stepDelta == 0) return false;
    Binding bd;
    int layer;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        layer = g_cfg.activeLayer;
        if (layer < 0 || layer > 2) layer = 0;
        layer = applyLayerOption(layer, id);
        auto it = g_cfg.layers[layer].bindings.find(id);
        if (it == g_cfg.layers[layer].bindings.end()) return false;
        bd = it->second;
    }
    const int slotIdx = static_cast<int>(currentModifierSnapshot());
    if (slotIdx < 0 || slotIdx >= kModifierCount) return false;
    const ActionSlot& slot = bd.shortPress[slotIdx];
    if (slot.type == ActionType::Noop || slot.action.empty()) return false;
    if (slot.type != ActionType::Builtin) {
        // REAPER actions / keyboard / MIDI: fire once per detent. Not
        // step-aware. Acceptable trade-off — for delta-aware behaviour
        // the user picks an encoder-aware builtin.
        runSlot_(slot, /*firing*/ true, /*pressed*/ false);
        return true;
    }
    auto bit = g_builtins.find(slot.action);
    if (bit == g_builtins.end() || !bit->second.run) return false;
    // Delta-aware builtins read `param` as the signed step. Trigger-only
    // builtins (toggles etc.) ignore it and fire once per detent.
    bit->second.run(/*firing*/ true, /*pressed*/ false, /*param*/ stepDelta);
    return true;
}

bool resolveTurnSlot(ButtonId id, ActionSlot& out, bool& own)
{
    own = false;
    if (!isUf1JogTurnId(id)) return false;
    Binding bd;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        int layer = g_cfg.activeLayer;
        if (layer < 0 || layer > 2) layer = 0;
        layer = applyLayerOption(layer, id);
        auto it = g_cfg.layers[layer].bindings.find(id);
        if (it == g_cfg.layers[layer].bindings.end()) return false;
        bd = it->second;
    }
    const int m = static_cast<int>(currentModifierSnapshot());
    if (m < 0 || m >= kModifierCount) return false;
    // Same Plain fallback as every key (fireResolvedSlot_), told apart so the
    // caller can make an empty Shift mean "finer".
    if (!slotIsEmpty_(bd.shortPress[m])) {
        own = true;
        out = bd.shortPress[m];
        return true;
    }
    const ActionSlot& pl = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (slotIsEmpty_(pl)) return false;
    out = pl;
    return true;
}

void runPressSlot(const ActionSlot& s)
{
    if (slotIsEmpty_(s)) return;
    runSlot_(s, /*firing*/ true, /*pressed*/ true);
}

bool runSlotWithStep(const ActionSlot& s, int step)
{
    if (slotIsEmpty_(s) || step == 0) return false;
    if (s.type != ActionType::Builtin) {
        runSlot_(s, /*firing*/ true, /*pressed*/ false);
        return true;
    }
    auto bit = g_builtins.find(s.action);
    if (bit == g_builtins.end() || !bit->second.run) return false;
    bit->second.run(/*firing*/ true, /*pressed*/ false, /*param*/ step);
    return true;
}

Uf1JogUserMode getUf1JogUser(int slot)
{
    if (slot < 0 || slot >= kUf1JogUserModes) return {};
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.uf1JogUser[slot];
}

void setUf1JogUser(int slot, const Uf1JogUserMode& m)
{
    if (slot < 0 || slot >= kUf1JogUserModes) return;
    Uf1JogUserMode v = m;
    if (static_cast<int>(v.name.size()) > kUf1JogUserNameMax) v.name.resize(kUf1JogUserNameMax);
    v.divider = std::clamp(v.divider, 1, kUf1JogUserDividerMax);
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (g_cfg.uf1JogUser[slot] == v) return;
    g_cfg.uf1JogUser[slot] = v;
    persistLocked_();
}

static bool userQuickSlotInRange_(int layer, int quick, int subBank, int slot)
{
    return layer    >= 0 && layer    < 3
        && quick    >= 0 && quick    < kQuicksPerLayer
        && subBank  >= 0 && subBank  < kSubBanksPerQuick
        && slot     >= 0 && slot     < kSlotsPerSubBank;
}

Binding getUserQuickSlot(int layer, int quick, int subBank, int slot)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, slot)) return {};
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.userQuicks[layer].quicks[quick]
              .subBanks[subBank].slots[slot];
}

void setUserQuickSlot(int layer, int quick, int subBank, int slot,
                      const Binding& bd)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, slot)) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.userQuicks[layer].quicks[quick]
        .subBanks[subBank].slots[slot] = bd;
    persistLocked_();
}

static bool uf1SoftBankInRange_(int bank, int slot)
{
    return bank >= 0 && bank < kUf1SoftBankStore
        && slot >= 0 && slot < kUf1SoftBankSlots;
}

Binding getUf1SoftBankSlot(int bank, int slot)
{
    if (!uf1SoftBankInRange_(bank, slot)) return {};
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.uf1SoftBanks[bank][slot];
}

void setUf1SoftBankSlot(int bank, int slot, const Binding& bd)
{
    if (!uf1SoftBankInRange_(bank, slot)) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.uf1SoftBanks[bank][slot] = bd;
    persistLocked_();
}

DynamicBankKind getUf1SoftBankDynamic(int bank, int mod)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return DynamicBankKind::None;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return DynamicBankKind::None;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.uf1SoftBankDynamic[bank][mod];
}

// ⇨ THE KIND FOR ONE SET: ITS OWN IF IT HAS ONE, ELSE PLAIN'S.
// A set is a full bank, so it can be its own dynamic bank — FX on Plain and
// Track Colours on Shift, say (Frank 2026-08-25: "ich kann bei beiden nicht eine
// dyn bank auf plain und eine andere auf shift legen"). None on a set means
// "nothing of my own", NOT "static": it falls back to Plain, which is what keeps
// a bank that is dynamic on Plain behaving exactly as it did under a held
// modifier — same keys, same FX gestures.
// *ownsSet says the answer came from the set itself. Callers need that to tell
// "this set IS this bank" (its keys are that bank's own push) from "this set is
// looking at Plain's bank" (where the modifiers are that bank's gestures).
DynamicBankKind getUf1SoftBankDynamicFor(int bank, int mod, bool* ownsSet)
{
    if (ownsSet) *ownsSet = false;
    const DynamicBankKind own = getUf1SoftBankDynamic(bank, mod);
    if (own != DynamicBankKind::None && mod != kDynamicKindSet) {
        if (ownsSet) *ownsSet = true;
        return own;
    }
    if (mod == kDynamicKindSet) return own;
    // ⇨ AND THE INHERITANCE ONLY MAKES SENSE WHERE THE MODIFIERS ARE BUSY.
    // A set with no kind of its own still sees Plain's FX bank, because there the
    // modifier IS the gesture and calling the set "not dynamic" is what sent the
    // press into an empty static slot and blanked the keys (regression
    // 2026-08-18). On every other kind the modifiers do nothing, so inheriting
    // only duplicated Plain's eight labels onto a set that fires nothing — the
    // set is the user's there, empty and dim like any other unassigned bank.
    const DynamicBankKind plain = getUf1SoftBankDynamic(bank, kDynamicKindSet);
    return dynamicKindUsesModifiers(plain) ? plain : DynamicBankKind::None;
}

// Number of UF1 soft-key banks actually IN USE = (highest in-use bank index
// + 1), min 1. A bank is in use if it is DYNAMIC (FX / param-groups / colours)
// or has any non-empty static slot. Used for the DAW-mode header "N/M" so the
// denominator reflects the real assigned banks (Frank 2026-08-04: was a fixed
// 9/10) and to bound the DAW bank paging so you can't step past them.
int uf1SoftBankInUseCount()
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    int highest = -1;
    for (int b = 0; b < kUf1SoftBankCount; ++b) {
        bool inUse = false;
        for (int m = 0; m < kSoftKeyModifierSets && !inUse; ++m)
            if (g_cfg.uf1SoftBankDynamic[b][m] != DynamicBankKind::None) inUse = true;
        for (int s = 0; !inUse && s < kUf1SoftBankSlots; ++s)
            if (!uf1BankSlotEmpty_(g_cfg.uf1SoftBanks[b][s])) inUse = true;
        if (inUse) highest = b;
    }
    return highest + 1 >= 1 ? highest + 1 : 1;
}

int uf1SideCarBankInUseCount(int set)
{
    if (set < 0 || set >= kUf1SideCarBankSets) return 1;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    int highest = -1;
    for (int r = 0; r < kUf1SideCarBankCount; ++r) {
        const int b = uf1SideCarBankBase(set) + r;
        bool inUse = false;
        for (int m = 0; m < kSoftKeyModifierSets && !inUse; ++m)
            if (g_cfg.uf1SoftBankDynamic[b][m] != DynamicBankKind::None) inUse = true;
        for (int s = 0; !inUse && s < kUf1SoftBankSlots; ++s)
            if (!uf1BankSlotEmpty_(g_cfg.uf1SoftBanks[b][s])) inUse = true;
        if (inUse) highest = r;
    }
    return highest + 1 >= 1 ? highest + 1 : 1;
}

void setUf1SoftBankDynamic(int bank, int mod, DynamicBankKind kind)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.uf1SoftBankDynamic[bank][mod] = kind;
    persistLocked_();
}

// Does this Sub-Bank hold anything at all — a name, a dynamic kind, or a slot
// with data in it? For the focused-track panel's jump menu, which lists the banks
// that exist rather than all 54 coordinates.
// ⇨ Uses the SERIALISER's predicate (bindingHasNoData_), not the dispatch one:
// the question here is "is there something here the user put there", which is
// exactly what the serialiser asks, and a label-only bank is a real bank
// ([[softkey-modifier-sets]]). Never hand this to a dispatch path.
std::string getSoftKeySetName(int setNo)
{
    int l = 0, q = 0;
    if (!softKeySetToLayerQuick(setNo, l, q)) return std::string();
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    const std::string& own = g_cfg.userQuicks[l].quicks[q].name;
    if (!own.empty()) return own;
    // Sets 8 and 9 ARE SSL's two rows, so they say so when unnamed rather than
    // coming up blank like a set nobody has filled in. Type over it and the
    // name is yours, exactly as with the other seven.
    if (setNo == 8) return "SSL Factory CS";
    if (setNo == 9) return "SSL Factory BC";
    return own;
}

void setSoftKeySetName(int setNo, const std::string& name)
{
    int l = 0, q = 0;
    if (!softKeySetToLayerQuick(setNo, l, q)) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.userQuicks[l].quicks[q].name = name;
    persistLocked_();
}

// ⇨ ONE SET'S WORTH, and it has to mirror exactly what clearBank wipes.
// A modifier set maps straight onto the slot Binding's modifier index (see
// capturePresetSlotLocked_), so a set holds something when one of its three
// gestures does. Label, colour and behaviour are per KEY and shared by both
// sets, so they say nothing about which set you are looking at.
static bool slotSetHasData_(const Binding& bd, int m)
{
    if (m < 0 || m >= kModifierCount) return false;
    return !slotHasNoData_(bd.shortPress[m])
        || !slotHasNoData_(bd.longPress[m])
        || !slotHasNoData_(bd.doublePress[m]);
}

bool subBankHasContent(int layer, int quick, int sub, int mod)
{
    if (layer < 0 || layer >= 3) return false;
    if (quick < 0 || quick >= kQuicksPerLayer) return false;
    if (sub   < 0 || sub   >= kSubBanksPerQuick) return false;
    if (mod   < 0 || mod   >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    const UserQuickSubBank& sb = g_cfg.userQuicks[layer].quicks[quick].subBanks[sub];
    if (!sb.name[mod].empty())                       return true;
    if (sb.dynamic[mod] != DynamicBankKind::None)    return true;
    // ⛔ PER SET. This took `mod` and then asked bindingHasNoData_, which reads
    // ALL four modifier slots of every key at once. So a bank with something on
    // Shift read as filled on Plain, the cell showed its fallback coordinate
    // name instead of a dash, and Clear could not make it a dash because Clear
    // only wipes the set you are on (Frank 2026-09-08: "wieso kann ich die
    // soft 1 und soft 3 namen mit clear nicht löschen").
    for (int i = 0; i < kSlotsPerSubBank; ++i)
        if (slotSetHasData_(sb.slots[i], mod))       return true;
    return false;
}

std::string getSubBankName(int layer, int quick, int sub, int mod)
{
    if (layer < 0 || layer >= 3) return std::string();
    if (quick < 0 || quick >= kQuicksPerLayer) return std::string();
    if (sub   < 0 || sub   >= kSubBanksPerQuick) return std::string();
    if (mod   < 0 || mod   >= kSoftKeyModifierSets) return std::string();
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.userQuicks[layer].quicks[quick].subBanks[sub].name[mod];
}

void setSubBankName(int layer, int quick, int sub, int mod, const std::string& name)
{
    if (layer < 0 || layer >= 3) return;
    if (quick < 0 || quick >= kQuicksPerLayer) return;
    if (sub   < 0 || sub   >= kSubBanksPerQuick) return;
    if (mod   < 0 || mod   >= kSoftKeyModifierSets) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.userQuicks[layer].quicks[quick].subBanks[sub].name[mod] = name;
    persistLocked_();
}

std::string getUf1SoftBankName(int bank, int mod)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return std::string();
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return std::string();
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.uf1SoftBankName[bank][mod];
}

void setUf1SoftBankName(int bank, int mod, const std::string& name)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.uf1SoftBankName[bank][mod] = name;
    persistLocked_();
}

SubBankLed getRmeBankLed(int rel)
{
    if (rel < 0 || rel >= kUf1RmeBankCount) return SubBankLed{};
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.rmeBankLed[rel];
}

void setRmeBankLed(int rel, const SubBankLed& led)
{
    if (rel < 0 || rel >= kUf1RmeBankCount) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.rmeBankLed[rel] = led;
    persistLocked_();
}

static bool subBankLedInRange_(int layer, int quick, int subBank)
{
    return layer    >= 0 && layer    < 3
        && quick    >= 0 && quick    < kQuicksPerLayer
        && subBank  >= 0 && subBank  < kSubBanksPerQuick;
}

SubBankLed getSubBankLed(int layer, int quick, int subBank, int mod)
{
    if (!subBankLedInRange_(layer, quick, subBank)) return {};
    if (mod < 0 || mod >= kSoftKeyModifierSets)     return {};
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    const auto& row = g_cfg.userQuicks[layer].quicks[quick].subBankLeds[subBank];
    // A set that never claimed its own appearance wears Plain's.
    if (mod != 0 && !row[mod].isSet) return row[0];
    return row[mod];
}

void resetSubBankLed(int layer, int quick, int subBank, int mod)
{
    if (!subBankLedInRange_(layer, quick, subBank)) return;
    if (mod <= 0 || mod >= kSoftKeyModifierSets) return;   // Plain is the base
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.userQuicks[layer].quicks[quick].subBankLeds[subBank][mod] =
        SubBankLed{};
    persistLocked_();
}

void setSubBankLed(int layer, int quick, int subBank, int mod,
                   const SubBankLed& app)
{
    if (!subBankLedInRange_(layer, quick, subBank)) return;
    if (mod < 0 || mod >= kSoftKeyModifierSets)     return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    SubBankLed v = app;
    v.isSet = (mod != 0);   // Plain is the base; the flag is a set's own claim
    g_cfg.userQuicks[layer].quicks[quick].subBankLeds[subBank][mod] = v;
    persistLocked_();
}

bool setOwnsDynamicKey(const Binding& bd, int mIdx)
{
    if (mIdx <= static_cast<int>(Modifier::Plain)) return false;
    if (mIdx >= kModifierCount)                    return false;
    const auto& sp = bd.shortPress[mIdx];
    return sp.type != ActionType::Noop || !sp.action.empty();
}

DynamicBankKind getSubBankDynamic(int layer, int quick, int subBank, int mod)
{
    if (!subBankLedInRange_(layer, quick, subBank)) return DynamicBankKind::None;
    if (mod < 0 || mod >= kSoftKeyModifierSets)     return DynamicBankKind::None;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank].dynamic[mod];
}

// Sub-Bank twin of getUf1SoftBankDynamicFor — same rule, same reasoning.
DynamicBankKind getSubBankDynamicFor(int layer, int quick, int subBank,
                                     int mod, bool* ownsSet)
{
    if (ownsSet) *ownsSet = false;
    const DynamicBankKind own = getSubBankDynamic(layer, quick, subBank, mod);
    if (own != DynamicBankKind::None && mod != kDynamicKindSet) {
        if (ownsSet) *ownsSet = true;
        return own;
    }
    if (mod == kDynamicKindSet) return own;
    // ⇨ AND THE INHERITANCE ONLY MAKES SENSE WHERE THE MODIFIERS ARE BUSY.
    // A set with no kind of its own still sees Plain's FX bank, because there the
    // modifier IS the gesture and calling the set "not dynamic" is what sent the
    // press into an empty static slot and blanked the keys (regression
    // 2026-08-18). On every other kind the modifiers do nothing, so inheriting
    // only duplicated Plain's eight labels onto a set that fires nothing — the
    // set is the user's there, empty and dim like any other unassigned bank.
    const DynamicBankKind plain =
        getSubBankDynamic(layer, quick, subBank, kDynamicKindSet);
    return dynamicKindUsesModifiers(plain) ? plain : DynamicBankKind::None;
}

void setSubBankDynamic(int layer, int quick, int subBank, int mod,
                       DynamicBankKind kind)
{
    if (!subBankLedInRange_(layer, quick, subBank)) return;
    if (mod < 0 || mod >= kSoftKeyModifierSets)     return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    auto& sb = g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank];
    sb.dynamic[mod] = kind;
    // ⇨ THE KIND REPLACES THE NAME, because the display prefers the name and a
    // named bank would otherwise keep saying the old thing after you made it a
    // Groups bank (Frank 2026-09-08: "banks machen rename nicht wenn ich z.B.
    // parameter dyn bank auswähle"). Clearing it here rather than letting the
    // kind win in the painter keeps the rule symmetric: rename after picking a
    // kind and your name shows again. Whatever you did last is what you see.
    // Both callers are a user picking from a menu, so nothing clears a name
    // behind the user's back.
    if (kind != DynamicBankKind::None) sb.name[mod].clear();
    persistLocked_();
}

// ---- Soft-Key Bank presets -----------------------------------------------

int bankPresetCount()
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return static_cast<int>(g_cfg.bankPresets.size());
}

SoftKeyBankPreset bankPresetAt(int idx)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.bankPresets.size()))
        return {};
    return g_cfg.bankPresets[idx];
}

int findBankPreset(const std::string& name)
{
    if (name.empty()) return -1;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    for (int i = 0; i < static_cast<int>(g_cfg.bankPresets.size()); ++i) {
        if (g_cfg.bankPresets[i].name == name) return i;
    }
    return -1;
}

// Read modifier set `mod` of `src` into a preset slot. The mirror image of
// applyPresetSlotLocked_, and the one place that knows what a preset slot
// carries: capturing Plain and Shift for the same preset would otherwise be
// these forty lines twice, and the second copy is the one that rots.
// Caller holds g_cfgMutex.
static void capturePresetSlotLocked_(const Binding& src, int mod, Binding& dst)
{
    // ONE layer's worth. A Binding carries all four; copying the lot would
    // make "save the Shift bank" quietly capture Plain, Cmd and Ctrl too.
    dst = Binding{};
    dst.behavior       = src.behavior;
    dst.label          = src.label;
    dst.labelIsUserSet = src.labelIsUserSet;
    // ⇨ ALL THREE GESTURES, NOT JUST THE SHORT PRESS. Saving only
    // shortPress[mod] meant recalling preset A over a bank that held B left
    // B's long- and double-press in place: the key then did A on a tap and B
    // on a hold, a combination the user never configured anywhere
    // (Frank 2026-08-18).
    dst.hasLongPress   = src.hasLongPress;
    dst.hasDoublePress = src.hasDoublePress;
    dst.longPress[0]   = src.longPress[mod];
    dst.doublePress[0] = src.doublePress[mod];
    dst.color[0] = src.color[0];
    dst.color[1] = src.color[1];
    dst.color[2] = src.color[2];
    dst.brightness = src.brightness;
    dst.inactiveColor[0] = src.inactiveColor[0];
    dst.inactiveColor[1] = src.inactiveColor[1];
    dst.inactiveColor[2] = src.inactiveColor[2];
    dst.inactiveBrightness = src.inactiveBrightness;
    dst.ledShowWhenEmpty   = src.ledShowWhenEmpty;
    dst.shortPress[0] = src.shortPress[mod];
    // Store the label this SET actually shows: its own if it has one, the
    // key's name only when saving Plain. Otherwise saving the Shift set
    // would quietly capture the Plain name.
    if (!src.shortPress[mod].label.empty())
        dst.label = src.shortPress[mod].label;
    else if (mod != 0)
        dst.label.clear();
}

// Does modifier set `mod` of this sub-bank hold anything worth capturing?
// ⚠ NOT subBankHasContent, for two reasons: that one asks the question of the
// WHOLE Binding, so it calls an empty Shift set occupied whenever the Plain set
// beside it is not — and it takes g_cfgMutex, which every caller here already
// holds. Same writer's-eye predicate (slotHasNoData_), narrowed to one set.
static bool subBankSetHasContentLocked_(const UserQuickSubBank& sb, int mod)
{
    if (!sb.name[mod].empty())                    return true;
    if (sb.dynamic[mod] != DynamicBankKind::None) return true;
    for (int i = 0; i < kSlotsPerSubBank; ++i) {
        if (!slotHasNoData_(sb.slots[i].shortPress[mod]))  return true;
        if (!slotHasNoData_(sb.slots[i].longPress[mod]))   return true;
        if (!slotHasNoData_(sb.slots[i].doublePress[mod])) return true;
    }
    return false;
}

// Does modifier set `mod` of this bank hold anything worth capturing? The UF1
// twin of subBankSetHasContentLocked_, and narrow for the same reason: the
// whole-Binding question would call an empty Shift set occupied whenever the
// Plain set beside it is not. Caller holds g_cfgMutex.
static bool uf1BankSetHasContentLocked_(int bank, int mod)
{
    if (!g_cfg.uf1SoftBankName[bank][mod].empty()) return true;
    if (g_cfg.uf1SoftBankDynamic[bank][mod] != DynamicBankKind::None)
        return true;
    for (int s = 0; s < kUf1SoftBankSlots; ++s) {
        const Binding& bd = g_cfg.uf1SoftBanks[bank][s];
        if (!slotHasNoData_(bd.shortPress[mod]))  return true;
        if (!slotHasNoData_(bd.longPress[mod]))   return true;
        if (!slotHasNoData_(bd.doublePress[mod])) return true;
    }
    return false;
}

bool uf1BankSetHasContent(int bank, int mod)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return false;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return uf1BankSetHasContentLocked_(bank, mod);
}

bool saveBankPreset(const std::string& name,
                    int layer, int quick, int subBank, int mod)
{
    if (name.empty()) return false;
    if (!userQuickSlotInRange_(layer, quick, subBank, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    const UserQuickSubBank& sb =
        g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank];
    SoftKeyBankPreset p;
    p.name = name;
    // ⇨ SAVING PLAIN TAKES SHIFT WITH IT. A bank is two full sets of keys, so a
    // preset of "this bank" that dropped the Shift half rebuilt half a bank and
    // left whatever the target had on Shift standing next to it (Frank
    // 2026-09-02). Only from Plain, and only when Shift actually holds
    // something: saving while you are ON Shift still means that one set, and a
    // preset with no Shift half keeps recalling into whichever set you choose.
    const bool takeShift = (mod == 0) && subBankSetHasContentLocked_(sb, 1);
    for (int s = 0; s < kSlotsPerSubBank; ++s) {
        capturePresetSlotLocked_(sb.slots[s], mod, p.slots[s]);
        if (takeShift)
            capturePresetSlotLocked_(sb.slots[s], 1, p.shiftSlots[s]);
    }
    p.hasShift = takeShift;
    int existing = -1;
    for (int i = 0; i < static_cast<int>(g_cfg.bankPresets.size()); ++i) {
        if (g_cfg.bankPresets[i].name == name) { existing = i; break; }
    }
    if (existing >= 0) g_cfg.bankPresets[existing] = std::move(p);
    else               g_cfg.bankPresets.push_back(std::move(p));
    persistLocked_();
    return true;
}

// Does this user preset carry a Shift half? For the confirm dialogs, which have
// to name what they are about to overwrite. Sibling of factoryBankSpills.
// Public face of subBankSetHasContentLocked_. The save dialog has to predict
// exactly what saveBankPreset will decide — asking subBankHasContent instead
// would have it promise "Plain and Shift" over an empty Shift set, because that
// one answers for the whole Binding and Plain beside it is not empty.
bool subBankSetHasContent(int layer, int quick, int sub, int mod)
{
    if (!userQuickSlotInRange_(layer, quick, sub, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return subBankSetHasContentLocked_(
        g_cfg.userQuicks[layer].quicks[quick].subBanks[sub], mod);
}

bool bankPresetSpills(int idx)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.bankPresets.size()))
        return false;
    return g_cfg.bankPresets[idx].hasShift;
}

bool renameBankPreset(int idx, const std::string& newName)
{
    if (newName.empty()) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.bankPresets.size()))
        return false;
    for (int i = 0; i < static_cast<int>(g_cfg.bankPresets.size()); ++i) {
        if (i == idx) continue;
        if (g_cfg.bankPresets[i].name == newName) return false;   // duplicate
    }
    g_cfg.bankPresets[idx].name = newName;
    persistLocked_();
    return true;
}

bool deleteBankPreset(int idx)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.bankPresets.size()))
        return false;
    g_cfg.bankPresets.erase(g_cfg.bankPresets.begin() + idx);
    persistLocked_();
    return true;
}

// Write one preset slot onto modifier set `mod` of `dst`. The user recall and
// the factory recall both go through here — they used to write different fields
// in different ways, so the two buttons in the same window left the bank in
// different states (Frank 2026-08-18). Caller holds g_cfgMutex.
static void applyPresetSlotLocked_(const Binding& src, int mod, Binding& dst)
{
    dst.shortPress[mod]  = src.shortPress[0];
    dst.longPress[mod]   = src.longPress[0];
    dst.doublePress[mod] = src.doublePress[0];
    // The flags are per-KEY, not per-set, so they are OR'd in: a preset that
    // brings a long press switches the column on, one without it must not
    // switch off a column another set is still using.
    dst.hasLongPress   = dst.hasLongPress   || src.hasLongPress;
    dst.hasDoublePress = dst.hasDoublePress || src.hasDoublePress;
    // ⇨ THE LABEL HAS TO COME ALONG, INTO ANY SET.
    // A preset slot's label may sit in Binding::label — that is where a key's
    // name lives, and where every preset saved before today put it. A modifier
    // set deliberately does NOT fall back to the Plain label, so recalling into
    // Shift without carrying it produced a set whose actions fired while the
    // screen stayed blank (Frank 2026-08-18: "LABELS ERSCHEINEN NICHT ABER
    // ACTION FEUERT"). Label-only slots vanished entirely.
    // Modifier sets only. On Plain the key's own name IS the label, and
    // duplicating it into the set would shadow the editor's Label field, which
    // writes Binding::label there.
    if (mod != 0 && dst.shortPress[mod].label.empty())
        dst.shortPress[mod].label = src.label;
    if (mod == 0) {
        dst.behavior       = src.behavior;
        dst.label          = src.label;
        dst.labelIsUserSet = src.labelIsUserSet;
        for (int c = 0; c < 3; ++c) {
            dst.color[c]         = src.color[c];
            dst.inactiveColor[c] = src.inactiveColor[c];
        }
        dst.brightness         = src.brightness;
        dst.inactiveBrightness = src.inactiveBrightness;
        dst.ledShowWhenEmpty   = src.ledShowWhenEmpty;
    }
}

bool recallBankPreset(int idx, int layer, int quick, int subBank, int mod)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.bankPresets.size()))
        return false;
    const SoftKeyBankPreset& p = g_cfg.bankPresets[idx];
    auto& sb = g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank];
    for (int s = 0; s < kSlotsPerSubBank; ++s) {
        // A preset with no Shift half lands in the set you are editing and
        // leaves the other one alone. A preset captured on Plain recalls into
        // Shift unchanged — the stored slot is one set's worth of gestures,
        // not a fixed Plain/Shift pair.
        // ⇨ ONE THAT CARRIES BOTH OWNS BOTH, exactly as a spilling factory bank
        // does: it was captured as a whole bank, so recalling it into a single
        // set would be the same half-a-bank the capture was fixed to avoid.
        applyPresetSlotLocked_(p.slots[s], p.hasShift ? 0 : mod, sb.slots[s]);
        if (p.hasShift)
            applyPresetSlotLocked_(p.shiftSlots[s], 1, sb.slots[s]);
    }
    // ⇨ THE PRESET'S NAME BECOMES THE BANK'S NAME. Recalling "Drum compression"
    // and then reading "Q2 Soft 3" in the banner is the bank telling you the one
    // thing you already knew (Frank 2026-09-02). Written only to the sets this
    // recall actually wrote, so a Plain-only preset does not rename Shift.
    sb.name[p.hasShift ? 0 : mod] = p.name;
    if (p.hasShift) sb.name[1] = p.name;
    // ⇨ AND IT STOPS BEING A DYNAMIC BANK. A bank with a kind IGNORES its eight
    // static slots — it computes them from the track — so recalling a preset
    // onto one wrote eight actions nobody could reach: the keys went on saying
    // FX while the matrix, reading the freshly written name, said the preset.
    // The set being written goes back to None; a set left untouched keeps
    // whatever it had (Frank 2026-09-02, Focus Set & Selsets onto an FX bank).
    sb.dynamic[p.hasShift ? 0 : mod] = DynamicBankKind::None;
    if (p.hasShift) sb.dynamic[1] = DynamicBankKind::None;
    persistLocked_();
    return true;
}

// ---- UF1 soft-key bank presets ------------------------------------------
// The UF1 twin of the six above. Same helpers, same two-set rule, its own list.

int uf1BankPresetCount()
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return static_cast<int>(g_cfg.uf1BankPresets.size());
}

Uf1BankPreset uf1BankPresetAt(int idx)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.uf1BankPresets.size()))
        return {};
    return g_cfg.uf1BankPresets[idx];
}

int findUf1BankPreset(const std::string& name)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    for (int i = 0; i < static_cast<int>(g_cfg.uf1BankPresets.size()); ++i)
        if (g_cfg.uf1BankPresets[i].name == name) return i;
    return -1;
}

bool saveUf1BankPreset(const std::string& name, int bank, int mod)
{
    if (name.empty()) return false;
    if (bank < 0 || bank >= kUf1SoftBankStore) return false;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    Uf1BankPreset p;
    p.name = name;
    // Saving Plain takes Shift with it when Shift holds something; saving while
    // ON Shift is that one set. Same rule as saveBankPreset.
    const bool takeShift = (mod == 0) && uf1BankSetHasContentLocked_(bank, 1);
    for (int s = 0; s < kUf1SoftBankSlots; ++s) {
        capturePresetSlotLocked_(g_cfg.uf1SoftBanks[bank][s], mod, p.slots[s]);
        if (takeShift)
            capturePresetSlotLocked_(g_cfg.uf1SoftBanks[bank][s], 1,
                                     p.shiftSlots[s]);
    }
    p.hasShift = takeShift;
    int existing = -1;
    for (int i = 0; i < static_cast<int>(g_cfg.uf1BankPresets.size()); ++i)
        if (g_cfg.uf1BankPresets[i].name == name) { existing = i; break; }
    if (existing >= 0) g_cfg.uf1BankPresets[existing] = std::move(p);
    else               g_cfg.uf1BankPresets.push_back(std::move(p));
    persistLocked_();
    return true;
}

bool renameUf1BankPreset(int idx, const std::string& newName)
{
    if (newName.empty()) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.uf1BankPresets.size()))
        return false;
    for (int i = 0; i < static_cast<int>(g_cfg.uf1BankPresets.size()); ++i)
        if (i != idx && g_cfg.uf1BankPresets[i].name == newName) return false;
    g_cfg.uf1BankPresets[idx].name = newName;
    persistLocked_();
    return true;
}

bool deleteUf1BankPreset(int idx)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.uf1BankPresets.size()))
        return false;
    g_cfg.uf1BankPresets.erase(g_cfg.uf1BankPresets.begin() + idx);
    persistLocked_();
    return true;
}

bool uf1BankPresetSpills(int idx)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.uf1BankPresets.size()))
        return false;
    return g_cfg.uf1BankPresets[idx].hasShift;
}

bool recallUf1BankPreset(int idx, int bank, int mod)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return false;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (idx < 0 || idx >= static_cast<int>(g_cfg.uf1BankPresets.size()))
        return false;
    const Uf1BankPreset& p = g_cfg.uf1BankPresets[idx];
    const int dstMod = p.hasShift ? 0 : mod;
    for (int s = 0; s < kUf1SoftBankSlots; ++s) {
        applyPresetSlotLocked_(p.slots[s], dstMod, g_cfg.uf1SoftBanks[bank][s]);
        if (p.hasShift)
            applyPresetSlotLocked_(p.shiftSlots[s], 1,
                                   g_cfg.uf1SoftBanks[bank][s]);
    }
    // The preset's name becomes the bank's name, and the bank stops being a
    // dynamic one — both for the reasons recallBankPreset spells out: a bank
    // with a kind ignores its static slots, so recalling onto one would write
    // four actions nobody could reach while the panel went on announcing FX.
    g_cfg.uf1SoftBankName[bank][dstMod]    = p.name;
    g_cfg.uf1SoftBankDynamic[bank][dstMod] = DynamicBankKind::None;
    if (p.hasShift) {
        g_cfg.uf1SoftBankName[bank][1]    = p.name;
        g_cfg.uf1SoftBankDynamic[bank][1] = DynamicBankKind::None;
    }
    persistLocked_();
    return true;
}

// ---- Soft-Key bank clipboard --------------------------------------------
// Session-only by design (see Bindings.h). The capture / apply helpers are the
// preset ones, so a copied bank carries exactly what a saved preset carries —
// all three gestures per set, the label rule, the LED and behaviour on Plain —
// and cannot drift from it.
namespace {
struct BankClipboard_ {
    bool            full     = false;
    bool            hasShift = false;
    Binding         slots[kSlotsPerSubBank];
    Binding         shiftSlots[kSlotsPerSubBank];
    std::string     name;                       // the copied set's bank name
    std::string     nameShift;
    DynamicBankKind dyn      = DynamicBankKind::None;   // the set's OWN kind
    DynamicBankKind dynShift = DynamicBankKind::None;
    std::string     label;                      // human text for the menu
};
BankClipboard_ g_bankClip;

// What a copy of a bank carries, and where it lands. The clipboard and a drag
// with Cmd held are the same copy; only the clipboard keeps it for later.
// Caller holds g_cfgMutex.
void captureBankLocked_(const UserQuickSubBank& sb, int mod, BankClipboard_& c)
{
    // Same rule as saveBankPreset: copying Plain takes Shift along when Shift
    // holds something, copying while ON Shift is that one set.
    const bool takeShift = (mod == 0) && subBankSetHasContentLocked_(sb, 1);
    for (int s = 0; s < kSlotsPerSubBank; ++s) {
        capturePresetSlotLocked_(sb.slots[s], mod, c.slots[s]);
        if (takeShift) capturePresetSlotLocked_(sb.slots[s], 1, c.shiftSlots[s]);
    }
    c.hasShift  = takeShift;
    c.name      = sb.name[mod];
    c.dyn       = sb.dynamic[mod];
    if (takeShift) { c.nameShift = sb.name[1]; c.dynShift = sb.dynamic[1]; }
    c.full      = true;
}
void applyBankLocked_(const BankClipboard_& c, UserQuickSubBank& sb, int mod)
{
    const int dstMod = c.hasShift ? 0 : mod;
    for (int s = 0; s < kSlotsPerSubBank; ++s) {
        applyPresetSlotLocked_(c.slots[s], dstMod, sb.slots[s]);
        if (c.hasShift)
            applyPresetSlotLocked_(c.shiftSlots[s], 1, sb.slots[s]);
    }
    sb.name[dstMod]    = c.name;
    // ⇨ AND THE KIND COMES ALONG, unlike recallBankPreset which clears it. A
    // preset is eight static slots, so recalling one onto a dynamic bank has to
    // make it static or the slots would be unreachable. A COPY is the cell
    // itself: copying a Favourites bank and pasting a static one would not be a
    // copy of anything (Frank 2026-09-04).
    sb.dynamic[dstMod] = c.dyn;
    if (c.hasShift) {
        sb.name[1]    = c.nameShift;
        sb.dynamic[1] = c.dynShift;
    }
}
}  // namespace

bool bankClipboardFull()     { std::lock_guard<std::mutex> lk(g_cfgMutex);
                               return g_bankClip.full; }
bool bankClipboardHasShift() { std::lock_guard<std::mutex> lk(g_cfgMutex);
                               return g_bankClip.full && g_bankClip.hasShift; }
std::string bankClipboardLabel() { std::lock_guard<std::mutex> lk(g_cfgMutex);
                                   return g_bankClip.full ? g_bankClip.label
                                                          : std::string(); }

bool copyBankToClipboard(int layer, int quick, int subBank, int mod,
                         const std::string& label)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    BankClipboard_ c;
    captureBankLocked_(g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank],
                       mod, c);
    c.label     = label;
    g_bankClip  = std::move(c);
    return true;
}

bool pasteBankFromClipboard(int layer, int quick, int subBank, int mod)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (!g_bankClip.full) return false;
    applyBankLocked_(g_bankClip,
                     g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank], mod);
    persistLocked_();
    return true;
}

bool clearBank(int layer, int quick, int subBank, int mod, bool bothSets)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    auto& sb = g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank];
    const Binding empty{};
    auto wipe = [&](int m) {
        for (int s = 0; s < kSlotsPerSubBank; ++s)
            applyPresetSlotLocked_(empty, m, sb.slots[s]);
        sb.name[m]    = std::string();
        sb.dynamic[m] = DynamicBankKind::None;
    };
    wipe(bothSets ? 0 : mod);
    if (bothSets) wipe(1);
    persistLocked_();
    return true;
}


// ---- UF1 soft-key bank clipboard ----------------------------------------
// ⚠ ITS OWN BUFFER, NOT THE UF8's. A UF8 bank is eight keys, a UF1 bank is
// four: one shared clipboard would either drop half a bank on the floor or
// fill four slots out of eight, and neither of those is a copy. Everything
// else follows the UF8 rules exactly — session-only, the same preset
// capture/apply helpers so a copied bank carries what a saved one carries,
// and copying Plain takes Shift along when Shift holds something.
namespace {
struct Uf1BankClipboard_ {
    bool            full     = false;
    bool            hasShift = false;
    Binding         slots[kUf1SoftBankSlots];
    Binding         shiftSlots[kUf1SoftBankSlots];
    std::string     name;                       // the copied set's bank name
    std::string     nameShift;
    DynamicBankKind dyn      = DynamicBankKind::None;   // the set's OWN kind
    DynamicBankKind dynShift = DynamicBankKind::None;
    std::string     label;                      // human text for the menu
};
Uf1BankClipboard_ g_uf1BankClip;

// The UF1 twins of captureBankLocked_ / applyBankLocked_. Caller holds g_cfgMutex.
void captureUf1BankLocked_(int bank, int mod, Uf1BankClipboard_& c)
{
    const bool takeShift = (mod == 0) && uf1BankSetHasContentLocked_(bank, 1);
    for (int s = 0; s < kUf1SoftBankSlots; ++s) {
        capturePresetSlotLocked_(g_cfg.uf1SoftBanks[bank][s], mod, c.slots[s]);
        if (takeShift)
            capturePresetSlotLocked_(g_cfg.uf1SoftBanks[bank][s], 1,
                                     c.shiftSlots[s]);
    }
    c.hasShift = takeShift;
    c.name     = g_cfg.uf1SoftBankName[bank][mod];
    c.dyn      = g_cfg.uf1SoftBankDynamic[bank][mod];
    if (takeShift) {
        c.nameShift = g_cfg.uf1SoftBankName[bank][1];
        c.dynShift  = g_cfg.uf1SoftBankDynamic[bank][1];
    }
    c.full     = true;
}
void applyUf1BankLocked_(const Uf1BankClipboard_& c, int bank, int mod)
{
    const int dstMod = c.hasShift ? 0 : mod;
    for (int s = 0; s < kUf1SoftBankSlots; ++s) {
        applyPresetSlotLocked_(c.slots[s], dstMod, g_cfg.uf1SoftBanks[bank][s]);
        if (c.hasShift)
            applyPresetSlotLocked_(c.shiftSlots[s], 1,
                                   g_cfg.uf1SoftBanks[bank][s]);
    }
    // The kind comes along, for the reason the UF8 paste documents: a copy that
    // turned a Favourites bank into a static one would not be a copy.
    g_cfg.uf1SoftBankName[bank][dstMod]    = c.name;
    g_cfg.uf1SoftBankDynamic[bank][dstMod] = c.dyn;
    if (c.hasShift) {
        g_cfg.uf1SoftBankName[bank][1]    = c.nameShift;
        g_cfg.uf1SoftBankDynamic[bank][1] = c.dynShift;
    }
}
}  // namespace

bool uf1BankClipboardFull()     { std::lock_guard<std::mutex> lk(g_cfgMutex);
                                  return g_uf1BankClip.full; }
bool uf1BankClipboardHasShift() { std::lock_guard<std::mutex> lk(g_cfgMutex);
                                  return g_uf1BankClip.full
                                      && g_uf1BankClip.hasShift; }
std::string uf1BankClipboardLabel() {
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_uf1BankClip.full ? g_uf1BankClip.label : std::string();
}

bool copyUf1BankToClipboard(int bank, int mod, const std::string& label)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return false;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    Uf1BankClipboard_ c;
    captureUf1BankLocked_(bank, mod, c);
    c.label       = label;
    g_uf1BankClip = std::move(c);
    return true;
}

bool pasteUf1BankFromClipboard(int bank, int mod)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return false;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (!g_uf1BankClip.full) return false;
    applyUf1BankLocked_(g_uf1BankClip, bank, mod);
    persistLocked_();
    return true;
}

bool clearUf1Bank(int bank, int mod, bool bothSets)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return false;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    const Binding empty{};
    auto wipe = [&](int m) {
        for (int s = 0; s < kUf1SoftBankSlots; ++s)
            applyPresetSlotLocked_(empty, m, g_cfg.uf1SoftBanks[bank][s]);
        g_cfg.uf1SoftBankName[bank][m]    = std::string();
        g_cfg.uf1SoftBankDynamic[bank][m] = DynamicBankKind::None;
    };
    wipe(bothSets ? 0 : mod);
    if (bothSets) wipe(1);
    persistLocked_();
    return true;
}

// ---- Drag and drop in the soft-key matrices ------------------------------
// See Bindings.h. A swap goes straight through the store rather than through a
// clipboard: it has to carry everything a place holds, including what a preset
// slot leaves out, and it must not touch the clipboard the user may be holding.
namespace {
// One key, whole on Plain, the Shift half otherwise. The long- and double-press
// flags belong to the key, not to a set, so a half swap leaves both keys with
// the columns either of them was using (the same OR as applyPresetSlotLocked_).
void swapKeyLocked_(Binding& a, Binding& b, int mod)
{
    if (mod == 0) { std::swap(a, b); return; }
    std::swap(a.shortPress[mod],  b.shortPress[mod]);
    std::swap(a.longPress[mod],   b.longPress[mod]);
    std::swap(a.doublePress[mod], b.doublePress[mod]);
    a.hasLongPress   = b.hasLongPress   = a.hasLongPress   || b.hasLongPress;
    a.hasDoublePress = b.hasDoublePress = a.hasDoublePress || b.hasDoublePress;
}

void copyKeyLocked_(const Binding& src, Binding& dst, int mod)
{
    Binding half;
    capturePresetSlotLocked_(src, mod, half);
    applyPresetSlotLocked_(half, mod, dst);
    if (mod == 0 && !(slotHasNoData_(src.shortPress[1])
                      && slotHasNoData_(src.longPress[1])
                      && slotHasNoData_(src.doublePress[1]))) {
        capturePresetSlotLocked_(src, 1, half);
        applyPresetSlotLocked_(half, 1, dst);
    }
}

// The LED of a bank's selector key goes with the bank (Frank 2026-11-03), the
// one difference from the clipboard, which leaves it behind.
void swapBankLocked_(int srcL, int srcQ, int srcSb, int dstL, int dstQ, int dstSb,
                     int mod)
{
    UserQuick& qa = g_cfg.userQuicks[srcL].quicks[srcQ];
    UserQuick& qb = g_cfg.userQuicks[dstL].quicks[dstQ];
    UserQuickSubBank& a = qa.subBanks[srcSb];
    UserQuickSubBank& b = qb.subBanks[dstSb];
    for (int s = 0; s < kSlotsPerSubBank; ++s)
        swapKeyLocked_(a.slots[s], b.slots[s], mod);
    const int endMod = (mod == 0) ? kSoftKeyModifierSets : mod + 1;
    for (int m = mod; m < endMod; ++m) {
        std::swap(a.name[m],    b.name[m]);
        std::swap(a.dynamic[m], b.dynamic[m]);
        std::swap(qa.subBankLeds[srcSb][m], qb.subBankLeds[dstSb][m]);
    }
}
}  // namespace

bool softKeyHasContent(const Binding& bd, int mod)
{
    if (mod == 0) return !bindingHasNoData_(bd);
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    return !(slotHasNoData_(bd.shortPress[mod])
             && slotHasNoData_(bd.longPress[mod])
             && slotHasNoData_(bd.doublePress[mod]));
}

bool dropBank(int srcL, int srcQ, int srcSb, int dstL, int dstQ, int dstSb,
              int mod, SoftKeyDrop how)
{
    if (!userQuickSlotInRange_(srcL, srcQ, srcSb, 0)) return false;
    if (!userQuickSlotInRange_(dstL, dstQ, dstSb, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets)       return false;
    if (srcL == dstL && srcQ == dstQ && srcSb == dstSb) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (how == SoftKeyDrop::Swap) {
        swapBankLocked_(srcL, srcQ, srcSb, dstL, dstQ, dstSb, mod);
    } else {
        const UserQuick& qa = g_cfg.userQuicks[srcL].quicks[srcQ];
        UserQuick&       qb = g_cfg.userQuicks[dstL].quicks[dstQ];
        BankClipboard_ c;
        captureBankLocked_(qa.subBanks[srcSb], mod, c);
        applyBankLocked_(c, qb.subBanks[dstSb], mod);
        qb.subBankLeds[dstSb][c.hasShift ? 0 : mod] =
            qa.subBankLeds[srcSb][c.hasShift ? 0 : mod];
        if (c.hasShift) qb.subBankLeds[dstSb][1] = qa.subBankLeds[srcSb][1];
    }
    persistLocked_();
    return true;
}

bool dropSoftKeySet(int srcSet, int dstSet, SoftKeyDrop how)
{
    // Sets 8 and 9 are SSL's rows, and those stay where they are.
    if (srcSet >= 8 || dstSet >= 8 || srcSet == dstSet) return false;
    int srcL = 0, srcQ = 0, dstL = 0, dstQ = 0;
    if (!softKeySetToLayerQuick(srcSet, srcL, srcQ)) return false;
    if (!softKeySetToLayerQuick(dstSet, dstL, dstQ)) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    UserQuick& a = g_cfg.userQuicks[srcL].quicks[srcQ];
    UserQuick& b = g_cfg.userQuicks[dstL].quicks[dstQ];
    if (how == SoftKeyDrop::Swap) {
        // One bank at a time rather than std::swap(a, b): a whole set does not
        // belong on the stack ([[windows-stack-overflow-config]]).
        for (int sb = 0; sb < kSubBanksPerQuick; ++sb)
            swapBankLocked_(srcL, srcQ, sb, dstL, dstQ, sb, /*mod*/ 0);
        std::swap(a.name, b.name);
    } else {
        b = a;
    }
    persistLocked_();
    return true;
}

bool dropUf8Key(int layer, int quick, int subBank, int srcSlot, int dstSlot,
                int mod, SoftKeyDrop how)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, srcSlot)) return false;
    if (!userQuickSlotInRange_(layer, quick, subBank, dstSlot)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    if (srcSlot == dstSlot) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    auto& sb = g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank];
    if (how == SoftKeyDrop::Swap) swapKeyLocked_(sb.slots[srcSlot], sb.slots[dstSlot], mod);
    else                          copyKeyLocked_(sb.slots[srcSlot], sb.slots[dstSlot], mod);
    persistLocked_();
    return true;
}

// The ten DAW banks only: the side-car's banks above them are ORC's.
bool dropUf1Bank(int src, int dst, int mod, SoftKeyDrop how)
{
    if (src < 0 || src >= kUf1SoftBankCount) return false;
    if (dst < 0 || dst >= kUf1SoftBankCount) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    if (src == dst) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (how == SoftKeyDrop::Swap) {
        for (int s = 0; s < kUf1SoftBankSlots; ++s)
            swapKeyLocked_(g_cfg.uf1SoftBanks[src][s], g_cfg.uf1SoftBanks[dst][s], mod);
        const int endMod = (mod == 0) ? kSoftKeyModifierSets : mod + 1;
        for (int m = mod; m < endMod; ++m) {
            std::swap(g_cfg.uf1SoftBankName[src][m],    g_cfg.uf1SoftBankName[dst][m]);
            std::swap(g_cfg.uf1SoftBankDynamic[src][m], g_cfg.uf1SoftBankDynamic[dst][m]);
        }
    } else {
        Uf1BankClipboard_ c;
        captureUf1BankLocked_(src, mod, c);
        applyUf1BankLocked_(c, dst, mod);
    }
    persistLocked_();
    return true;
}

bool dropUf1Key(int srcBank, int srcSlot, int dstBank, int dstSlot, int mod,
                SoftKeyDrop how)
{
    if (srcBank < 0 || srcBank >= kUf1SoftBankCount) return false;
    if (dstBank < 0 || dstBank >= kUf1SoftBankCount) return false;
    if (srcSlot < 0 || srcSlot >= kUf1SoftBankSlots) return false;
    if (dstSlot < 0 || dstSlot >= kUf1SoftBankSlots) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    if (srcBank == dstBank && srcSlot == dstSlot) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    Binding& a = g_cfg.uf1SoftBanks[srcBank][srcSlot];
    Binding& b = g_cfg.uf1SoftBanks[dstBank][dstSlot];
    if (how == SoftKeyDrop::Swap) swapKeyLocked_(a, b, mod);
    else                          copyKeyLocked_(a, b, mod);
    persistLocked_();
    return true;
}

// ---- Factory Rea-Sixty soft-key bank presets -----------------------------
// Curated from Rea-Sixty's own built-ins only (Frank's locked curation,
// backlog 2026-06-22). Labels ≤12 chars — the old note here said 8, which
// has not been the cap for some time (Frank 2026-09-02). Built
// once, lazily, into a static table (uses mkBuiltin from this TU).

static const std::vector<SoftKeyBankPreset>& factoryReaSixtyBanks_()
{
    static const std::vector<SoftKeyBankPreset> kBanks = []() {
        // action, label, param. ⇨ THE PARAM IS NOT DECORATION. selset_cycle
        // returns immediately on param == 0 — it is an encoder action and the
        // param is the direction — so "Cycle Sets" sat on a key that could
        // never do anything (Frank 2026-09-02, "Cycle Sets macht nix").
        // Anything registered with an `int param` that it reads needs one here.
        struct SlotDef { const char* action; const char* label; int param; };
        // Up to sixteen: the first eight are Plain, the rest are Shift, and a
        // list of eight or fewer leaves the Shift set alone entirely. Anything
        // past sixteen would be a bank that does not exist, so it is dropped —
        // and unlike the old cut at eight, that cannot happen unnoticed, because
        // every list here is right above this line.
        auto bank = [](const char* presetName,
                       std::initializer_list<SlotDef> slots) {
            SoftKeyBankPreset p;
            p.name = presetName;
            int i = 0;
            for (const auto& s : slots) {
                if (i >= kSlotsPerSubBank * 2) break;
                Binding b = mkBuiltin(s.action, Behavior::Momentary, s.label,
                                      255, 255, 255, s.param);
                if (i < kSlotsPerSubBank) p.slots[i] = b;
                else { p.shiftSlots[i - kSlotsPerSubBank] = b; p.hasShift = true; }
                ++i;
            }
            return p;
        };
        // Labels up to 12 chars — the UF8 top-soft-key LCD width
        // (buildPluginSlotName caps at 12; the resolver centre-pads to 12).
        std::vector<SoftKeyBankPreset> v;
        // All fifteen encoder modes: eight on Plain, seven on Shift. The bank
        // used to stop at eight and the other seven were unreachable from it.
        // ⚠ "Focus Wheel" was the label on encoder_focus, and that builtin is
        // MOUSEWHEEL — every other readout in the program calls it that. The old
        // name is a leftover and named the one mode nobody could find.
        v.push_back(bank("Encoder Modes", {
            {"encoder_nav",       "Ch Select", 0},
            {"encoder_instance",  "Inst Cycle", 0},
            {"encoder_fx_cycle",  "FX Cycle", 0},
            {"encoder_fx_move",   "FX Move", 0},
            {"encoder_cs_cycle",  "CS Cycle", 0},
            {"encoder_markers",   "Markers", 0},
            {"encoder_nudge",     "Nudge", 0},
            {"encoder_focus",     "Mousewheel", 0},
            // Shift
            {"encoder_bc_cycle",           "BC Cycle", 0},
            {"encoder_fav_cycle",          "Fav Cycle", 0},
            {"encoder_selset_cycle",       "Selset Cycle", 0},
            {"encoder_bank_by_1",          "Bank by 1", 0},
            {"encoder_last_param",         "Last Param", 0},
            {"encoder_fx_scroll_all",      "FX Scroll", 0},
            {"encoder_instance_scroll_all","Inst Scroll", 0},
            {"encoder_lanes",              "Lanes", 0},
        }));
        // Nine to sixteen fill the SHIFT set, which is how the Sticky Pot keys
        // get in: pinning one parameter to a strip is the same trade as pinning
        // one track to the surface, so they belong on the same bank rather than
        // on one of their own (Frank 2026-09-02). Entry nine is Shift's first key,
        // so the three land side by side under the ones they belong with.
        v.push_back(bank("Focus Set & Selsets", {
            {"focus_set_pin",          "Pin Focused", 0},
            {"focus_set_add",             "Focus Add", 0},
            {"focus_set_remove",          "Focus Remove", 0},
            {"focus_set_toggle", "Focus Toggle", 0},
            {"focus_set_replace", "Focus = Sel", 0},
            // ⇨ SLOT 6 IS DELIBERATELY EMPTY. It carried "Pin Focused", which
            // took REAPER's last-touched track — a second idea of "which track"
            // beside the selection, and the thing that made this whole family
            // confusing (Frank 2026-09-10: "klar brauchen wir NICHT beide! nur
            // selected"). Its work is FOCUS ADD's now. The slot stays blank
            // rather than being closed up, because the three Sticky Pot keys
            // below are placed by POSITION: entry nine is Shift's first key, and
            // shifting everything up by one would scatter them onto Plain.
            {"", "", 0},
            {"focus_set_clear",           "Focus Clear", 0},
            // ⇨ SCOPE, NOT CYCLE. selset_cycle sat here as "Cycle Sets" and was
            // the wrong kind of thing for this bank twice over: it is an ENCODER
            // action whose param is a direction, and stepping the numbered slots
            // is not what a Focus Set bank is for. What belongs here is the
            // scope, because setting it on one surface and pressing on the other
            // is the failure this bank invites — Frank set UF1 and then wondered
            // why the UF8 did nothing (2026-09-02).
            {"focus_scope_cycle",           "Focus Scope", 0},
            {"sticky_pot_get_next",         "Pin Sticky", 0},
            {"sticky_pot_pair",             "Pair Sticky", 0},
            {"sticky_pot_toggle",           "Sticky OnOff", 0},
        }));
        // ⛔ NINE ENTRIES IN AN EIGHT-SLOT BANK IS A SILENT LOSS. This list used
        // to carry temp_selset_pin_uf1_channel ("Pin This Ch") in sixth place,
        // which put it at nine, and the loop above stops at kSlotsPerSubBank — so
        // the NINTH, Cycle Sets, was dropped without a word. The manual described
        // the bank that was meant (it lists Cycle Sets and not Pin This Ch), so
        // the code was the one that was wrong.
        // And that entry did not belong here twice over: it pins the channel the
        // UF1 is SHOWING, which is nothing a UF8 key can mean on a rig without a
        // UF1. It lives where it makes sense, on the UF1's own SOFT key, out of
        // the box (Frank 2026-09-01: "wieso ist im focus set factory set eine
        // action für uf1 drin?").
        v.push_back(bank("Plug-in Ops", {
            {"show_focused_plugin_gui",      "FX GUI", 0},
            {"show_fx_chain",                "FX Chain", 0},
            {"close_all_fx_guis",            "Close All FX", 0},
            {"plugin_bypass",                "Bypass", 0},
            {"plugin_offline",               "Offline", 0},
            {"plugin_preset_prev",           "Preset Prev", 0},
            {"plugin_preset_next",           "Preset Next", 0},
            {"ssl_strip_mode_toggle_with_gui", "SSL Strip", 0},
        }));
        v.push_back(bank("Learn / Master", {
            {"learn_hud_toggle",        "Learn HUD", 0},
            {"touch_to_learn_toggle",   "Touch Learn", 0},
            {"master_pin_strip1",       "Master Left", 0},
            {"master_pin_strip8",       "Master Right", 0},
            {"focused_panel_toggle",    "Panel", 0},
            {"uc1_outgain_fader_toggle","Out Gain", 0},
        }));
        // ⛔ CS Favourites und BC Favourites standen hier als statische Bänke aus
        // acht switch_cs_N / switch_bc_N. Sie sind seit 2026-09-02 DYNAMISCHE
        // ARTEN (DynamicBankKind::CsFavourites / BcFavourites), was dasselbe tut
        // und dabei live bleibt statt eine Momentaufnahme zu sein. Zwei Bänke
        // weniger heisst ausserdem: fünf passen in die sechs Plätze eines Sets,
        // und "Load full set" lässt nichts mehr liegen (Frank 2026-09-02:
        // "Die haben wir doch schon als dynamic banks?").
        // Brightness — replaces the old "View / Utility" filler bank (Focus
        // CS/BC did nothing, the rest was junk). Only brightness is genuinely
        // useful here, so make the whole bank coherent: all / LCDs / LEDs ×
        // up / down (Frank 2026-06-23). Generic DAW actions (deselect, arm,
        // zoom) the user binds himself to a free Quick.
        v.push_back(bank("Brightness", {
            {"brightness_both_up",   "Bright +", 0},
            {"brightness_both_down", "Bright -", 0},
            {"brightness_lcds_up",   "LCDs +", 0},
            {"brightness_lcds_down", "LCDs -", 0},
            {"brightness_leds_up",   "LEDs +", 0},
            {"brightness_leds_down", "LEDs -", 0},
        }));
        return v;
    }();
    return kBanks;
}

// ---- Factory Rea-Sixty UF1 bank presets ---------------------------------
// Five curated banks of four keys, Frank's pick 2026-09-09. Same shape as the
// UF8 table above and the same rules: up to EIGHT entries, the first four on
// Plain and the rest on Shift, anything past eight dropped because it would be
// a bank that does not exist.
// ⚠ WHAT IS NOT HERE IS THE POINT. Nothing that already has a key of its own on
// the UF1 (FLIP, MASTER, 5-8, SCRUB, CYCLE, CLICK), and no scene lists: Hue and
// OBS scenes are DYNAMIC kinds, which stay live where a snapshot would not —
// the same reason CS / BC Favourites left the UF8 table on 2026-09-02.
static const std::vector<Uf1BankPreset>& factoryUf1Banks_()
{
    static const std::vector<Uf1BankPreset> kBanks = []() {
        struct SlotDef { const char* action; const char* label; int param; };
        auto bank = [](const char* presetName,
                       std::initializer_list<SlotDef> slots) {
            Uf1BankPreset p;
            p.name = presetName;
            int i = 0;
            for (const auto& sd : slots) {
                if (i >= kUf1SoftBankSlots * 2) break;
                Binding b = mkBuiltin(sd.action, Behavior::Momentary, sd.label,
                                      255, 255, 255, sd.param);
                if (i < kUf1SoftBankSlots) p.slots[i] = b;
                else { p.shiftSlots[i - kUf1SoftBankSlots] = b; p.hasShift = true; }
                ++i;
            }
            return p;
        };
        std::vector<Uf1BankPreset> v;
        // The jog wheel is the UF1's own thing and its seven modes are otherwise
        // reachable only one at a time through the cycle. Eight entries: both
        // halves full.
        v.push_back(bank("Jog Modes", {
            {"jog_mode_playhead", "Playhead", 0},
            {"jog_mode_scrub",    "Scrub",    0},
            {"jog_mode_items",    "Items",    0},
            {"jog_mode_envelope", "Envelope", 0},
            // Shift
            {"jog_mode_razor",    "Razor",     0},
            {"jog_mode_fades",    "Fades",     0},
            {"jog_mode_lanes",    "Lanes",     0},
            {"jog_mode_cycle",    "Jog Mode", 0},
        }));
        // The UF8's Plug-in Ops bank, cut to four. ssl_strip_mode_toggle is not
        // in it: the UF1 has the 360 key for that. The preset browser is.
        v.push_back(bank("Plug-in Ops", {
            {"show_focused_plugin_gui", "Plug-in GUI",    0},
            {"show_fx_chain",           "FX Chain",  0},
            {"plugin_bypass",           "FX Bypass",    0},
            {"close_all_fx_guis",       "Close All", 0},
            // Shift
            {"plugin_preset_prev",      "Preset <",  0},
            {"plugin_preset_next",      "Preset >",  0},
            {"plugin_offline",          "FX Offline",   0},
            {"uf1_presets",             "UF1 Presets",   0},
        }));
        // "Pin This Ch" pins the channel the UF1 is SHOWING, which is why it
        // left the UF8's Focus Set bank on 2026-09-01. This is where it belongs.
        // ⛔ PARAM 1, BECAUSE THIS BANK SITS ON THE DISPLAY SOFT-KEYS. Those are
        // the UF1's RIGHT half and belong to the selection; the fader side is the
        // left half's business. With the default 0 this key pinned the channel
        // the FADER was showing while the seven keys beside it worked on the
        // selection, so in Extender mode it took the wrong track and its lamp
        // reported that wrong track too (Frank 2026-09-13). The UF1's own SOFT
        // key above the fader keeps param 0 — same action, other half.
        v.push_back(bank("Focus Set", {
            {"focus_set_toggle_uf1_channel",    "Focus Chan", 1},
            {"focus_set_pin",             "Pin Focused", 0},
            {"focus_set_add",                "Focus Add",   0},
            {"focus_set_clear",              "Focus Clear", 0},
            // Shift
            {"focus_set_remove",             "Focus Remove",0},
            {"focus_set_toggle",    "Focus Toggle",0},
            {"focus_set_replace", "Focus = Sel", 0},
            {"focus_scope_cycle",              "Focus Scope", 0},
        }));
        // ⇨ STICKY POT, ITS OWN BANK ON THE UF1 (Frank 27.09.2026: "wo sind pin
        // sticky, pair sticky und sticky on/off für UF1 als factory bank?"). The
        // UF8 carries them on its Focus Set bank's Shift half; the UF1's Focus
        // Set is full on both halves (4 + 4), so they sit next to it instead.
        v.push_back(bank("Sticky Pot", {
            {"sticky_pot_get_next", "Pin Sticky",   0},
            {"sticky_pot_pair",     "Pair Sticky",  0},
            {"sticky_pot_toggle",   "Sticky OnOff", 0},
        }));
        // Recording control only. The scenes themselves are the ObsScenes
        // dynamic kind; a bank of three is the honest size of what is left.
        // (The "RME Monitor" preset left on 25.09.2026 with the RME actions:
        // those are bound in ORC now.)
        v.push_back(bank("OBS", {
            {"obs_record_toggle",  "OBS Rec",   0},
            {"obs_record_pause",   "OBS Pause", 0},
            {"obs_chapter_marker", "OBS Chapter",   0},
        }));
        // As on the UF8, plus sleep_now, which is in no bank there and has no
        // key of its own anywhere.
        v.push_back(bank("Brightness", {
            {"brightness_both_up",   "Bright +", 0},
            {"brightness_both_down", "Bright -", 0},
            {"brightness_lcds_up",   "LCD +",   0},
            {"brightness_lcds_down", "LCD -",   0},
            // Shift
            {"brightness_leds_up",   "LED +",   0},
            {"brightness_leds_down", "LED -",   0},
            {"sleep_now",            "Sleep",    0},
        }));
        return v;
    }();
    return kBanks;
}

int factoryUf1BankPresetCount()
{
    return static_cast<int>(factoryUf1Banks_().size());
}

Uf1BankPreset factoryUf1BankPresetAt(int idx)
{
    const auto& banks = factoryUf1Banks_();
    if (idx < 0 || idx >= static_cast<int>(banks.size())) return {};
    return banks[idx];
}

bool factoryUf1BankSpills(int idx)
{
    const auto& banks = factoryUf1Banks_();
    if (idx < 0 || idx >= static_cast<int>(banks.size())) return false;
    return banks[idx].hasShift;
}

bool recallFactoryUf1BankPreset(int idx, int bank, int mod)
{
    if (bank < 0 || bank >= kUf1SoftBankStore) return false;
    if (mod  < 0 || mod  >= kSoftKeyModifierSets) return false;
    const auto& banks = factoryUf1Banks_();
    if (idx < 0 || idx >= static_cast<int>(banks.size())) return false;
    const Uf1BankPreset p = banks[idx];   // copy before taking the lock
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    for (int s = 0; s < kUf1SoftBankSlots; ++s) {
        applyPresetSlotLocked_(p.slots[s], p.hasShift ? 0 : mod,
                               g_cfg.uf1SoftBanks[bank][s]);
        // ⇨ A CURATED BANK IS THE WHOLE BANK: WHAT IT DOES NOT FILL, IT CLEARS.
        // Writing Shift only where the bank has one left the previous bank's
        // Shift half standing under the new Plain half (the UF8 learned that on
        // 2026-09-02, recalling Focus Set over Encoder Modes).
        applyPresetSlotLocked_(p.hasShift ? p.shiftSlots[s] : Binding{},
                               1, g_cfg.uf1SoftBanks[bank][s]);
    }
    g_cfg.uf1SoftBankName[bank][p.hasShift ? 0 : mod]    = p.name;
    g_cfg.uf1SoftBankDynamic[bank][p.hasShift ? 0 : mod] = DynamicBankKind::None;
    if (p.hasShift) {
        g_cfg.uf1SoftBankName[bank][1]    = p.name;
        g_cfg.uf1SoftBankDynamic[bank][1] = DynamicBankKind::None;
    }
    persistLocked_();
    return true;
}

int factoryBankPresetCount()
{
    return static_cast<int>(factoryReaSixtyBanks_().size());
}

SoftKeyBankPreset factoryBankPresetAt(int idx)
{
    const auto& banks = factoryReaSixtyBanks_();
    if (idx < 0 || idx >= static_cast<int>(banks.size())) return {};
    return banks[idx];
}

bool recallFactoryBankPreset(int idx, int layer, int quick, int subBank, int mod)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, 0)) return false;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return false;
    const auto& banks = factoryReaSixtyBanks_();
    if (idx < 0 || idx >= static_cast<int>(banks.size())) return false;
    const SoftKeyBankPreset p = banks[idx];   // copy before taking the lock
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    auto& sb = g_cfg.userQuicks[layer].quicks[quick].subBanks[subBank];
    // ⇨ A SPILLING BANK OWNS BOTH SETS. With eight or fewer entries the recall
    // touches only the set you are on, which is the 2026-08-18 fix and stays:
    // assigning the whole Binding took the other set and the long/double presses
    // with it. A bank that spills is a different thing — it was built as sixteen
    // keys — so it writes Plain from slots and Shift from shiftSlots, and the
    // dialog says so before you press it (Frank 2026-09-02).
    for (int s = 0; s < kSlotsPerSubBank; ++s) {
        // Same writer as the user recall, one slot and one set at a time.
        applyPresetSlotLocked_(p.slots[s], p.hasShift ? 0 : mod, sb.slots[s]);
        // ⇨ A FACTORY BANK OWNS BOTH HALVES, INCLUDING THE ONE IT DOES NOT FILL.
        // It used to write Shift only when it had one, so recalling a short bank
        // over a spilling one left the previous bank's Shift half standing under
        // the new Plain half — Frank loaded Focus Set over Encoder Modes and kept
        // the encoder modes on Shift (2026-09-02). A curated bank is the whole
        // bank: what it does not fill, it clears.
        applyPresetSlotLocked_(p.hasShift ? p.shiftSlots[s] : Binding{},
                               1, sb.slots[s]);
    }
    // Same rule as the user recall: a bank is called what it was recalled from.
    // "Encoder Modes" in the banner, not "Q3 Soft 1".
    sb.name[p.hasShift ? 0 : mod] = p.name;
    if (p.hasShift) sb.name[1] = p.name;
    // ⇨ AND IT STOPS BEING A DYNAMIC BANK. A bank with a kind IGNORES its eight
    // static slots — it computes them from the track — so recalling a preset
    // onto one wrote eight actions nobody could reach: the keys went on saying
    // FX while the matrix, reading the freshly written name, said the preset.
    // The set being written goes back to None; a set left untouched keeps
    // whatever it had (Frank 2026-09-02, Focus Set & Selsets onto an FX bank).
    sb.dynamic[p.hasShift ? 0 : mod] = DynamicBankKind::None;
    if (p.hasShift) sb.dynamic[1] = DynamicBankKind::None;
    persistLocked_();
    return true;
}

// Does this factory bank fill both sets? For the confirm dialogs, which have to
// name what they are about to overwrite.
bool factoryBankSpills(int idx)
{
    const auto& banks = factoryReaSixtyBanks_();
    if (idx < 0 || idx >= static_cast<int>(banks.size())) return false;
    return banks[idx].hasShift;
}

int loadFactoryReaSixtySet(int layer, int quick, int mod)
{
    if (layer < 0 || layer >= 3) return -1;
    if (quick < 0 || quick >= kQuicksPerLayer) return -1;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return -1;
    const auto& banks = factoryReaSixtyBanks_();
    // std::clamp, not std::min — Windows <windows.h> defines a min() macro that
    // breaks std::min on MSVC (error C2589). banks.size() ≥ 0, so clamping the
    // low end at 0 is equivalent to min(size, kSubBanksPerQuick).
    const int n = std::clamp(static_cast<int>(banks.size()),
                             0, kSubBanksPerQuick);
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        for (int sb = 0; sb < n; ++sb) {
            for (int s = 0; s < kSlotsPerSubBank; ++s) {
                // ⇨ ONE SET, like every other recall. This used to assign whole
                // Bindings, so loading the factory set wiped the Shift set of all
                // 48 slots while the dialog only warned about "48 slots"
                // (Frank 2026-08-18). Its sibling recallFactoryBankPreset has
                // taken a `mod` since modifier sets existed; this one never got
                // the parameter.
                auto& dst = g_cfg.userQuicks[layer].quicks[quick]
                                .subBanks[sb].slots[s];
                applyPresetSlotLocked_(banks[sb].slots[s],
                                       banks[sb].hasShift ? 0 : mod, dst);
                if (banks[sb].hasShift)
                    applyPresetSlotLocked_(banks[sb].shiftSlots[s], 1, dst);
            }
        }
        persistLocked_();
    }
    return n;
}

bool dispatchUserQuickSlot(int layer, int quick, int subBank,
                           int slot, bool pressed)
{
    if (!userQuickSlotInRange_(layer, quick, subBank, slot)) return false;

    Binding bd;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        bd = g_cfg.userQuicks[layer].quicks[quick]
                .subBanks[subBank].slots[slot];
    }

    // Press-key namespace uses a synthetic "layer" derived from
    // (layer, quick, subBank) so the keys never collide with the real
    // (layer 0..2, id) press-timer keyspace.
    const int  syntheticLayer = 100
                              + layer * (kQuicksPerLayer * kSubBanksPerQuick)
                              + quick * kSubBanksPerQuick
                              + subBank;
    const ButtonId pseudoId   = static_cast<ButtonId>(0x4000 + slot);
    const uint32_t k = pressKey(syntheticLayer, pseudoId);

    const bool longPressArmed =
        bd.hasLongPress && bd.behavior == Behavior::Momentary;
    const auto& shortP = bd.shortPress;
    const auto& longP  = bd.longPress;

    if (longPressArmed) {
        if (pressed) {
            const Modifier mod = bankModifierSnapshot();
            const int      m   = static_cast<int>(mod);
            std::lock_guard<std::mutex> lk(g_pressMx);
            PressRecord rec;
            rec.start = std::chrono::steady_clock::now();
            rec.mod   = mod;
            // Plain-fallback long slot (see effectiveLongSlot_).
            const ActionSlot& ls = effectiveLongSlot_(bd, m);
            if (!slotIsEmpty_(ls)) {
                rec.longArmed = true;
                rec.longSlot  = ls;
                rec.id        = pseudoId;   // > 256, so no LED tag (as before)
            }
            g_pressStart[k] = std::move(rec);
        } else {
            bool                                have  = false;
            bool                                fired = false;
            std::chrono::steady_clock::duration held{};
            int                                 m     = 0;
            {
                std::lock_guard<std::mutex> lk(g_pressMx);
                auto it = g_pressStart.find(k);
                if (it != g_pressStart.end()) {
                    have  = true;
                    fired = it->second.longFired;
                    held  = std::chrono::steady_clock::now() - it->second.start;
                    m     = static_cast<int>(it->second.mod);
                    g_pressStart.erase(it);
                }
            }
            // Skip if the threshold timer already fired the long slot.
            if (have && !fired) {
                if (held >= kLongPressThreshold)
                    runSlot_(effectiveLongSlot_(bd, m), /*firing*/ true, /*pressed*/ false);
                else
                    runSlot_(shortP[m], /*firing*/ true, /*pressed*/ false);
            }
        }
        return true;
    }

    // ⇨ TOGGLE AND HOLD PICK THE HELD SET TOO.
    // This used to be filled in only for Momentary, which was harmless while a
    // soft-key had one set. With sets AND the Behavior combo both exposed, a
    // Toggle key showed its Shift label and fired its PLAIN action, or nothing
    // at all when Plain was empty (Frank 2026-08-18).
    int slotMod = static_cast<int>(bankModifierSnapshot());
    if (bd.behavior == Behavior::Momentary) {
        std::lock_guard<std::mutex> lk(g_pressMx);
        if (pressed) {
            PressRecord rec;
            rec.start = std::chrono::steady_clock::now();
            rec.mod   = bankModifierSnapshot();
            g_pressStart[k] = std::move(rec);
            slotMod = static_cast<int>(g_pressStart[k].mod);
        } else {
            auto it = g_pressStart.find(k);
            if (it != g_pressStart.end()) {
                slotMod = static_cast<int>(it->second.mod);
                g_pressStart.erase(it);
            }
        }
    }
    const bool firing = firingFor_(bd.behavior, shortP[slotMod], pressed);
    runSlot_(shortP[slotMod], firing, pressed);
    return shortP[slotMod].type != ActionType::Noop
        || !shortP[slotMod].action.empty();
}

// UF1 soft-key bank slot dispatch — same long-press + modifier-matrix
// logic as dispatchUserQuickSlot, but addressed by (bank, slot) on the
// global uf1SoftBanks store, with a distinct press-timer keyspace.
// One slot's engaged state: a stateful builtin that reports "on", or a REAPER
// action whose toggle state is 1. Everything else is stateless and reads as off.
static bool actionSlotActive(const ActionSlot& s)
{
    switch (s.type) {
        case ActionType::Noop: return false;
        case ActionType::Builtin:
            return builtinHasState(s.action) && builtinStateOfStep(s.action, s);
        case ActionType::Reaper: {
            if (s.action.empty() || !host().toggleState) return false;
            int aid = std::atoi(s.action.c_str());
            if (aid <= 0 && host().namedCommand) aid = host().namedCommand(s.action.c_str());
            if (aid > 0) {
                const int st = host().toggleState(s.section, aid);
                if (st >= 0) return st == 1;
            }
            return false;
        }
        case ActionType::Keyboard:
        case ActionType::Midi:
            return false;
    }
    return false;
}

// ⇨ ONE MODIFIER SET ONLY — for the soft-keys.
// A soft-key slot is TWO BANKS in one Binding, and its label and its dispatch
// both follow the held set. The union below then lit a key because the set you
// were NOT holding had an engaged action, so the row showed one bank's names
// over the other bank's lights (Frank 2026-08-18).
bool bindingHasActiveSlotForSet(const Binding& bd, int mod)
{
    if (mod < 0 || mod >= kModifierCount) return false;
    return actionSlotActive(bd.shortPress[mod]) || actionSlotActive(bd.longPress[mod]);
}

static std::map<std::string, std::function<int()>>& builtinLevels_()
{
    static std::map<std::string, std::function<int()>> m;
    return m;
}

void setBuiltinLevel(const std::string& name, std::function<int()> levelOf)
{
    builtinLevels_()[name] = std::move(levelOf);
}

int bindingLevelForSet(const Binding& bd, int mod)
{
    if (mod < 0 || mod >= kModifierCount) return -1;
    const ActionSlot& s = bd.shortPress[mod];
    if (s.type != ActionType::Builtin) return -1;
    const auto& m = builtinLevels_();
    const auto it = m.find(s.action);
    return (it != m.end() && it->second) ? it->second() : -1;
}

bool bindingHasActiveSlot(const Binding& bd)
{
    // Walk all modifier slots (short + long press) — a stateful action
    // bound to e.g. Shift+Btn360 should light the cell after toggling
    // even when Plain is Noop. Matches the routing-row LED convention.
    // For an ordinary button the four slots are one key's gestures; only the
    // soft-key stores hold two banks, and those ask the per-set version above.
    for (const auto& s : bd.shortPress) if (actionSlotActive(s)) return true;
    for (const auto& s : bd.longPress)  if (actionSlotActive(s)) return true;
    return false;
}

std::string uf1SoftBankKeyLabel(int bank, int slot, int mod)
{
    const Binding b = getUf1SoftBankSlot(bank, slot);
    // ⇨ THE FOUR KEYS FOLLOW THE HELD MODIFIER — hold SHIFT and the
    // bank shows its Shift layer. The layers and the dispatch were
    // always there; only the labels stayed on Plain, so the keys
    // fired one thing and the screen said another (Frank 2026-08-18).
    // Binding::label names the key and belongs to Plain; a modifier
    // layer carries its own in ActionSlot::label, and an empty layer
    // shows EMPTY rather than borrowing the Plain name.
    const int mIdx = (mod >= 0 && mod < kSoftKeyModifierSets)
                   ? mod : static_cast<int>(bankModifierSnapshot());
    const bool plainLayer = (mIdx == static_cast<int>(Modifier::Plain));
    const auto& sp = b.shortPress[mIdx];
    if (!sp.label.empty())                  return sp.label;
    if (plainLayer && !b.label.empty())     return b.label;
    if (!sp.action.empty())                 return softKeyFallbackLabel(sp);
    return std::string();
}

bool dispatchUf1SoftBankSlot(int bank, int slot, bool pressed, int mod)
{
    if (!uf1SoftBankInRange_(bank, slot)) return false;
    // The set this press belongs to: the one named, else the one held.
    const Modifier setMod = (mod >= 0 && mod < kSoftKeyModifierSets)
                          ? static_cast<Modifier>(mod) : bankModifierSnapshot();

    Binding bd;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        bd = g_cfg.uf1SoftBanks[bank][slot];
    }

    const int      syntheticLayer = 200 + bank;   // clear of 0..2 + user-quick 100+
    const ButtonId pseudoId       = static_cast<ButtonId>(0x5000 + slot);
    const uint32_t k = pressKey(syntheticLayer, pseudoId);

    const bool longPressArmed =
        bd.hasLongPress && bd.behavior == Behavior::Momentary;
    const auto& shortP = bd.shortPress;
    const auto& longP  = bd.longPress;

    if (longPressArmed) {
        if (pressed) {
            const Modifier pm  = setMod;
            const int      m   = static_cast<int>(pm);
            std::lock_guard<std::mutex> lk(g_pressMx);
            PressRecord rec;
            rec.start = std::chrono::steady_clock::now();
            rec.mod   = pm;
            // Plain-fallback long slot (see effectiveLongSlot_).
            const ActionSlot& ls = effectiveLongSlot_(bd, m);
            if (!slotIsEmpty_(ls)) {
                rec.longArmed = true;
                rec.longSlot  = ls;
                rec.id        = pseudoId;   // > 256, so no LED tag (as before)
            }
            g_pressStart[k] = std::move(rec);
        } else {
            bool                                have  = false;
            bool                                fired = false;
            std::chrono::steady_clock::duration held{};
            int                                 m     = 0;
            {
                std::lock_guard<std::mutex> lk(g_pressMx);
                auto it = g_pressStart.find(k);
                if (it != g_pressStart.end()) {
                    have  = true;
                    fired = it->second.longFired;
                    held  = std::chrono::steady_clock::now() - it->second.start;
                    m     = static_cast<int>(it->second.mod);
                    g_pressStart.erase(it);
                }
            }
            // Skip if the threshold timer already fired the long slot.
            if (have && !fired) {
                if (held >= kLongPressThreshold)
                    runSlot_(effectiveLongSlot_(bd, m), /*firing*/ true, /*pressed*/ false);
                else
                    runSlot_(shortP[m], /*firing*/ true, /*pressed*/ false);
            }
        }
        return true;
    }

    // ⇨ TOGGLE AND HOLD PICK THE HELD SET TOO.
    // This used to be filled in only for Momentary, which was harmless while a
    // soft-key had one set. With sets AND the Behavior combo both exposed, a
    // Toggle key showed its Shift label and fired its PLAIN action, or nothing
    // at all when Plain was empty (Frank 2026-08-18).
    int slotMod = static_cast<int>(setMod);
    if (bd.behavior == Behavior::Momentary) {
        std::lock_guard<std::mutex> lk(g_pressMx);
        if (pressed) {
            PressRecord rec;
            rec.start = std::chrono::steady_clock::now();
            rec.mod   = setMod;
            g_pressStart[k] = std::move(rec);
            slotMod = static_cast<int>(g_pressStart[k].mod);
        } else {
            auto it = g_pressStart.find(k);
            if (it != g_pressStart.end()) {
                slotMod = static_cast<int>(it->second.mod);
                g_pressStart.erase(it);
            }
        }
    }
    const bool firing = firingFor_(bd.behavior, shortP[slotMod], pressed);
    runSlot_(shortP[slotMod], firing, pressed);
    return shortP[slotMod].type != ActionType::Noop
        || !shortP[slotMod].action.empty();
}

void setLayerName(int layer, const std::string& name)
{
    if (layer < 0 || layer > 2) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.layers[layer].name = name;
    persistLocked_();
}

void setLayerVpotDefaultMode(int layer, const std::string& mode)
{
    if (layer < 0 || layer > 2) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.layers[layer].vpotDefaultMode = mode;
    persistLocked_();
}

void setLayerAutoMixer(int layer, bool flag)
{
    // Layer 0 (Layer 1) doesn't carry the flag per resolved Q5.
    if (layer < 1 || layer > 2) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.layers[layer].autoWhenMixerVisible = flag;
    if (flag) {
        // Architectural invariant: at most one layer flagged.
        const int other = (layer == 1) ? 2 : 1;
        g_cfg.layers[other].autoWhenMixerVisible = false;
    }
    persistLocked_();
}

void resetLayerToDefaults(int layer)
{
    if (layer < 0 || layer > 2) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    // Heap-allocate — see load() for sizeof(Config) rationale.
    auto tmpPtr = std::make_unique<Config>();
    Config& tmp = *tmpPtr;
    seedFactoryDefaults_(tmp);
    g_cfg.layers[layer] = std::move(tmp.layers[layer]);
    // ⇨ AND THE LAYER'S SOFT-KEYS. They live in a parallel store, so a reset
    // that only swapped the button map left all 144 top-soft-key slots in
    // place — "reset to defaults" that kept most of the layer
    // (Frank 2026-08-18). Same store the export/import pair forgot.
    g_cfg.userQuicks[layer] = std::move(tmp.userQuicks[layer]);
    persistLocked_();
}

std::vector<std::string> builtinNames()
{
    // No lock — g_builtins is populated once at startup before the USB
    // thread starts and never mutated thereafter. Safe to read.
    std::vector<std::string> out;
    out.reserve(g_builtins.size());
    for (auto& kv : g_builtins) {
        if (kv.first.rfind("__", 0) == 0) continue;  // skip internal sentinels
        out.push_back(kv.first);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string builtinDisplayName(const std::string& name)
{
    auto it = g_builtins.find(name);
    if (it == g_builtins.end() || it->second.displayName.empty()) return name;
    return it->second.displayName;
}

// ⇨ A SOFT-KEY LABEL OF LAST RESORT — NEVER THE RAW BUILTIN ID.
// When a slot carries an action but no label of its own, something has to be
// shown, and that something used to be `sp.action`: "switch_bc_8" on the LCD,
// which is code and has no business on the surface (Frank 2026-08-18). It only
// ever surfaced on a MODIFIER SET, because Plain quietly borrowed the key's own
// name — a set deliberately does not, and rightly so.
// Favourite switches get the same wording the factory bank uses ("BC Fav 8"),
// so an unassigned favourite reads the same on either set. Everything else gets
// its curated twelve-character name, and only then the registered display
// name, trimmed. The old comment said the caller caps it, which is true and
// was not enough: a cap cuts a sentence mid-word, it does not shorten it.
bool uf1ControlShowsLabel(ButtonId id)
{
    return id == ButtonId::Uf1ChannelSoftKey
        || (id >= ButtonId::Uf1DisplaySoft1 && id <= ButtonId::Uf1DisplaySoft4);
}

std::string softKeyFallbackLabel(const ActionSlot& sp)
{
    if (sp.action.empty()) return {};
    const bool isCsFav = sp.action.rfind("switch_cs_", 0) == 0;
    const bool isBcFav = sp.action.rfind("switch_bc_", 0) == 0;
    if (isCsFav || isBcFav) {
        const int n = std::atoi(sp.action.c_str() + 10);
        if (n >= 1 && n <= 8) {
            char buf[16];
            snprintf(buf, sizeof(buf), "%s Fav %d", isCsFav ? "CS" : "BC", n);
            return buf;
        }
    }
    if (sp.type == ActionType::Builtin) {
        // ⇨ THE CURATED SHORT NAME FIRST, and this is the SECOND time that
        // sentence has had to be written. autoLabelForAction_ in
        // SettingsScreen.cpp learned it on 2026-09-02; this function, which
        // feeds seven paint sites on three surfaces, was left on the long name
        // and the OBS actions made it obvious ("OBS: start / stop recording"
        // arrives as "OBS: start " on a twelve-character cell, Frank
        // 2026-09-07). builtinDisplayName is the PICKER's sentence. Every
        // builtin carries a twelve-character name in kBuiltinLabels for exactly
        // this moment.
        if (const char* sh = builtinShortLabel(sp.action); sh && *sh) return sh;
        std::string d = builtinDisplayName(sp.action);
        if (d.size() > 12) d.resize(12);
        return d;
    }
    return sp.action;   // REAPER command ids etc. — the user can name those
}

bool builtinUsesParam(const std::string& name)
{
    auto it = g_builtins.find(name);
    if (it == g_builtins.end()) return false;
    return it->second.usesParam;
}

bool builtinUsesText(const std::string& name)
{
    auto it = g_builtins.find(name);
    if (it == g_builtins.end()) return false;
    return it->second.usesText;
}

// Single source of truth for built-in → category grouping. The Settings
// action picker (SettingsScreen) and the Stream Deck bridge both call this so
// the two can never drift. Keep in sync with builtinCategoryOrder() below.
const char* builtinCategory(const std::string& n)
{
    if (n.rfind("__", 0) == 0) return "";

    if (n.rfind("switch_fav_", 0) == 0 || n.rfind("copy_fav_", 0) == 0
     || n == "fav_cycle"
     || n.rfind("switch_cs_", 0) == 0 || n.rfind("copy_cs_", 0) == 0
     || n == "cs_cycle"
     || n.rfind("switch_bc_", 0) == 0 || n.rfind("copy_bc_", 0) == 0
     || n == "bc_cycle"
     || n == "fav_copy_own_toggle"
     || n == "cs_copy_own_toggle" || n == "bc_copy_own_toggle")
        return "Favourites";

    if (n == "instance_cycle" || n == "fx_cycle"
     || n == "fx_scroll_all"  || n == "instance_scroll_all"
     || n == "fx_move"
     || n == "instance_next"  || n == "instance_prev"
     || n == "bc_track_scroll"
     || n == "bc_track_scroll_select"
     || n == "select_relative"
     || n == "track_scroll"
     || n == "track_select_range"
     || n == "focus_set_scroll"
     || n == "playhead_nudge"
     || n == "mouse_scroll")
        return "Cycle Actions";

    if (n.rfind("selection_mode_", 0) == 0)
        return "Selection Modes";

    // Hue Mode's own actions. uf1_hue is named here rather than under Hardware
    // Modes so all of Hue sits in one place in the picker — the UF1 mode is not
    // useful without the scene actions next to it.
    if (n.rfind("hue_", 0) == 0 || n == "uf1_hue")
        return "Hue";

    // DynaMount's own actions (the presets). The mode itself stays under
    // Selection Modes with the others.
    if (n.rfind("dynamount_", 0) == 0)
        return "DynaMount";

    if (n.rfind("encoder_", 0) == 0 || n.rfind("uf1_encoder_", 0) == 0)
        return "Encoder Modes";

    // ⇨ jog_nav_* IS HIDDEN, NOT GONE.
    // The five collective nav builtins are what the cross fired before it became
    // bindable per mode. Their meaning depends on the active mode, which is
    // exactly the thing the Jog Actions replaced, so offering them in the picker
    // only invites the question "what does this one do?" (Frank 2026-08-18).
    // Still registered, because configs written before today point at them and a
    // dangling name would dispatch to nothing.
    if (n.rfind("jog_nav_", 0) == 0) return "";
    if (n.rfind("jog_mode_", 0) == 0)
        return "Jog Modes";

    // Fixed item lanes: the verbs both surfaces share (plan docs/fixed-lanes-plan.md).
    if (n.rfind("lane_", 0) == 0)
        return "Lanes";

    // What the modes DO, as opposed to which mode is engaged. Kept apart from
    // "Jog Modes" so neither list becomes the leftovers drawer (Frank
    // 2026-08-18): the mode switches there, the named actions here.
    if (n.rfind("jog_", 0) == 0)
        return "Jog Actions";

    if (n == "flip" || n == "pan_force"
     || n == "mixer_toggle" || n == "home"
     || n == "folder_mode" || n == "show_only_selected"
     || n == "vca_mode" || n == "vca_spill_selected" || n == "vca_spill_exit"
     || n == "strip_spill"
     || n.rfind("ssl_strip_mode_", 0) == 0
     || n.rfind("uf8_plugin_mode_", 0) == 0
     || n == "uc1_outgain_fader_toggle"
     || n == "learn_hud_toggle"
     || n == "touch_to_learn_toggle"
     || n == "focused_panel_toggle"
     || n == "mode_banner_toggle"
     || n == "tcp_follows_selection_toggle"
     || n == "surface_mirror_tcp"
     || n == "surface_mirror_mcp"
     || n.rfind("marker_overlay_", 0) == 0
     || n == "uf1_time_display_step"
     || n == "uf1_flip" || n == "uf1_master"
     || n == "uf1_five_to_eight" || n == "uf1_vpot_reset"
     // ⛔ both were bindable with a description and a label and sat in no
     // category, so the picker never offered them. Found 2026-09-21 by the
     // category check in tools/check_builtin_docs.py.
     || n == "uf1_above_vpot_push"
     || n == "uf1_encoder_mode_dispatch"
     || n == "uf1_presets"
     || n.rfind("uf1_strip_mode_", 0) == 0
     || n.rfind("uf1_view_", 0) == 0
     // The RME side-car is a UF1 mode like the views. It sat under RME in
     // v0.6.5, a category Rea-Sixty's picker leaves out (those are ORC's to
     // bind), so it could only be reached from the Stream Deck (forum
     // 2026-10-14).
     || n == "uf1_rme"
     || n == "uf1_extender" || n == "uf1_extender_side"
     || n == "uf8_swap_units"
     || n == "restart")
        return "Hardware Modes";

    if (n == "show_focused_plugin_gui"
     || n == "show_fx_chain"
     || n == "close_all_fx_guis"
     || n.rfind("plugin_", 0) == 0)
        return "Plug-in";

    if (n.rfind("layer_select", 0) == 0)
        return "Layer";
    // ⇨ SETS 8 AND 9 ARE OFFERED ONCE, UNDER SSL. softkey_bank_1 / _2 are the
    // coordinate jumps onto Layer 1's Q1/Q2, which ARE the SSL rows, so the
    // picker listed each of those two sets twice under the same words: once
    // here and once as domain_cs / domain_bc (Frank 2026-09-04 "8 und 9
    // entdoppeln"). The SSL pair is the one that stays visible — it is the
    // FACTORY binding of the two Quick keys and upgradeSanitize rewrites it
    // there on every load, so it has to remain pickable to be restorable.
    // Both keep firing wherever they are already bound; only the picker entry
    // goes, which is what an empty category means here.
    if (n == "softkey_bank_1" || n == "softkey_bank_2")
        return "";
    if (n.rfind("softkey_bank_", 0) == 0
     || n.rfind("softkey_set_", 0) == 0
     // Not "Bank / Page" where uf1_bank_step lives: that category is about
     // MOVING, and this one names a bank the way softkey_bank_select does.
     || n == "uf1_bank_select")
        return "Soft-Key Bank";

    if (n == "domain_cs" || n == "domain_bc"
     || n == "ssl_softkey"
     || n.rfind("ssl_bank_", 0) == 0)
        return "SSL";

    if (n == "bank_left"  || n == "bank_right"
     || n == "page_left"  || n == "page_right"
     || n == "bank_by_1_left" || n == "bank_by_1_right"
     || n == "uf1_bank_step" || n == "uf1_page_step"
     || n == "uf1_dyn_bank_page"
     || n == "bank_follows_selection_toggle")
        return "Bank / Page";

    if (n.rfind("auto_", 0) == 0) return "Automation";
    if (n.rfind("zoom_", 0) == 0) return "Zoom";

    if (n == "send_this" || n == "recv_this"
     || n.rfind("send_all_", 0) == 0
     || n.rfind("recv_all_", 0) == 0
     // Was in no category until 2026-09-21, see uf1_above_vpot_push above.
     || n == "uf1_sends_receives_toggle")
        return "Sends / Receives";

    if (n.rfind("selset_", 0) == 0
     // The Focus Set family lives in the same picker category as the numbered
     // Selection Sets — they are the same idea at two lifetimes, one saved and
     // one built on the fly. The temp_selset_ prefix is gone (v39); the rename
     // migration is the only thing that still knows those names.
     || n.rfind("focus_set_", 0) == 0
     || n.rfind("focus_scope_", 0) == 0) return "Selection Sets";

    if (n.rfind("param_group_", 0) == 0
     || n == "multi_select_as_temp_group_toggle")
        return "Parameter Groups";

    if (n == "selection_clear_all"
     || n == "tracks_arm_all"
     || n == "track_polarity_toggle"
     || n == "ripple_cycle"
     || n == "automation_zero_all")
        return "Tracks";

    if (n.rfind("master_pin_", 0) == 0) return "Master";
    if (n.rfind("brightness_", 0) == 0) return "Brightness";
    // Sleep is the same family as the brightness steps — it is where a
    // user looks for "make the panel go dark" — so it shares the category
    // rather than adding one for a single action.
    if (n == "sleep_now") return "Brightness";

    if (n == "mod_shift" || n == "mod_cmd" || n == "mod_ctrl"
     || n == "uf1_fine_toggle")
        return "Modifiers";

    if (n.rfind("fx_param_", 0) == 0)
        return "FX Param";

    if (n.rfind("sticky_pot_", 0) == 0)
        return "Sticky Pot";

    if (n.rfind("obs_", 0) == 0)
        return "OBS";

    // TotalMix FX over OSC (RmeManager): the control-room keys of the RME
    // side-car's factory bank. Their own group, like OBS and Hue.
    if (n.rfind("rme_", 0) == 0)
        return "RME";

    // The computer's media keys and volume (orc/OrcMedia.h). Only ORC registers
    // them, so only ORC's window lists them.
    if (n.rfind("media_", 0) == 0)
        return "Media";

    // ORC's DAW bridge: which connected DAW the UF8 shows.
    if (n.rfind("daw_slot_", 0) == 0)
        return "DAW";

    // ORC's extensions (orc/ExtActions.cpp): what each one offers, and calling
    // up its face. Only ORC registers them, from the extensions it loaded.
    if (n.rfind("ext:", 0) == 0 || n.rfind("ext_show:", 0) == 0 || n.rfind("ext_show_all:", 0) == 0)
        return "Extensions";

    return "";
}

// One sentence on what an action DOES, for the picker's tooltip and its search.
//
// The display name is a label, not an explanation. "8 sends of focused track"
// says nothing about the eight FADERS being taken over, and a UF1-only user
// reading it had no way to find out short of binding it and pressing (forum
// 2026-08-25). The names cannot carry the answer: they are one line on a
// hardware LCD.
//
// ⛔ EVERY LINE HERE WAS READ OFF THE HANDLER, never off the name. That is the
// whole cost of this table and the reason it is worth having. When you add a
// builtin, open its registration and describe what the lambda does, including
// what `param` means if it reads one. A plausible invention is worse than the
// name it replaces, because the name at least does not claim to explain.
//
// Coverage is checked, not assumed: every registered builtin resolves here.
// tools/check_builtin_docs.py walks main.cpp's registrations against this file
// and fails on a gap, so a new action cannot ship without a line.
struct BuiltinDoc { const char* name; const char* text; };

// Exact names.
static const BuiltinDoc kBuiltinDocs[] = {
    { "flip",
      "UF8/UC1. Faders and V-Pots swap jobs. Any fader touch in flight is "
      "dropped so the release cannot write a pan value as a volume." },
    { "pan_force",
      "UF8/UC1. The V-Pots leave whatever they were doing and ride track "
      "Pan. The escape hatch out of a cycle or REC mode." },
    { "uf1_flip",
      "UF1. Fader and V-Pot swap jobs: the fader takes Pan, or in Plugin "
      "mode the parameter of the V-Pot you last used, and the knob above "
      "it takes Volume." },
    { "uf1_master",
      "UF1. Puts the strip on the MASTER bus. The whole strip follows, "
      "not just the fader." },
    { "uf1_vpot_reset",
      "UF1. Resets one channel V-Pot's parameter to its factory default. "
      "Param 0 to 3 picks the pot. Channel view only." },
    { "uf1_fine_toggle",
      "UF1. Halves the V-Pot resolution for fine work. Follows the view: "
      "Channel fines the four channel pots, Meter fines the meter pots." },
    { "uf1_extender",
      "UF1. Makes the UF1 the ninth strip of the UF8's bank instead of an "
      "independent channel. Releases a Focus Set pin, the two are "
      "mutually exclusive." },
    { "uf1_extender_side",
      "UF1. Whether the extender sits to the left or the right of the "
      "UF8's eight. With two UF8s also between them: left, middle, right." },
    { "uf8_swap_units",
      "UF8. With two UF8s, swaps which one is the left unit and which the "
      "right. Needs Second UF8 on in Settings, Devices. With one UF8 it "
      "does nothing." },
    { "uf1_presets",
      "UF1. Opens the preset browser for whichever plug-in the current "
      "view resolves. Reads SSL's own library from disk, not REAPER's "
      "preset list." },
    { "uf1_time_display_step",
      "UF1. Steps the big display's time format: Time (minutes:seconds), "
      "then Bars, then Samples. Independent of the units REAPER's own ruler "
      "and transport are set to. The field flashes the name of the format "
      "it just moved to." },
    { "uf1_five_to_eight",
      "UF1. DAW mode: swaps between tracks 1-4 and 5-8 of the window. "
      "Sends mode: pages the window of four sends." },
    { "uf1_sends_receives_toggle",
      "UF1. Flips the routing view between the track's SENDS and its "
      "RECEIVES. The window jumps back to the first group. Also on Shift "
      "plus 5-8." },
    { "uf1_above_vpot_push",
      "UF1. The push on the V-Pot above the fader: centres the pan, or resets "
      "the parameter the pot is on to its default." },
    { "uf1_bank_select",
      "UF1. Engages one soft-key bank outright, param 1 to 10, instead of "
      "stepping towards it. Lights up while that bank is the one showing." },
    { "uf1_bank_step",
      "UF1. Moves the selection eight tracks at a time. Param sign picks "
      "the direction." },
    { "uf1_page_step",
      "UF1. Steps the soft-key BANK in DAW mode, the plug-in's parameter "
      "PAGE in Plugin mode, and the meter's page in Meter view. Param "
      "sign picks the direction." },
    { "uf1_dyn_bank_page",
      "UF1. Pages WITHIN the active dynamic soft-key bank (the FX list, "
      "the colours). Does nothing on a static or single-page bank, "
      "deliberately, rather than moving something else." },
    { "uf1_view_cycle",
      "UF1. Steps through the four modes in order: Plugin, DAW, Meter, "
      "Sends." },
    { "ssl_strip_mode_toggle",
      "UF8/UC1. The fader drives the SSL channel strip's own Fader Level "
      "instead of REAPER's track volume." },
    { "ssl_strip_mode_toggle_with_gui",
      "UF8/UC1. As SSL Strip Mode, and opens the strip's plug-in window "
      "with it." },
    { "uf1_strip_mode_toggle",
      "UF1. The fader drives the SSL channel strip's own Out-Gain instead "
      "of REAPER's track volume." },
    { "uf1_strip_mode_toggle_with_gui",
      "UF1. As UF1 Strip Mode, and opens the strip's plug-in window with "
      "it." },
    { "uf8_plugin_mode_toggle",
      "UF8. All eight strips become the controls of ONE learned plug-in "
      "instead of eight tracks. Needs a plug-in that qualifies, or the "
      "mode drops straight back out." },
    { "uf8_plugin_mode_toggle_with_gui",
      "UF8. As UF8 Plug-in Mode, and pops that plug-in's window on entry, "
      "closing it on exit." },
    { "uc1_outgain_fader_toggle",
      "UC1. Switches the Out-Gain knob between the mapped strip parameter "
      "and REAPER's track volume. Works on tracks with no channel strip "
      "at all." },
    { "restart",
      "Re-opens the USB devices without the trip through REAPER's "
      "Preferences. This restarts the DEVICES, not the extension: new "
      "code still needs a REAPER restart." },
    { "mixer_toggle",
      "Opens or closes the Rea-Sixty Settings window." },
    { "home",
      "Clears every routing override at once and returns faders and "
      "V-Pots to plain track volume and pan. Also drops the active Quick "
      "on this layer." },
    { "selection_mode_norm",
      "Back to NORM: SEL selects, V-Pots pan. Always sets it, never "
      "toggles, so it is a safe panic button." },
    { "selection_mode_rec",
      "SEL arms the track for recording and its LED shows the arm state. "
      "Firing it again returns to NORM." },
    { "selection_mode_rec_mon",
      "SEL arms the track AND flips input monitoring. Firing it again "
      "returns to NORM." },
    { "selection_mode_auto",
      "SEL colours by the track's automation mode and the V-Pot scrolls "
      "through the modes. Leaving the mode reverts tracks the Selection "
      "Set had armed." },
    { "selection_mode_instance",
      "Each strip's V-Pot walks EVERY FX on that strip's track. Push "
      "toggles the active one's window. Called FX Cycle; the internal "
      "name says instance for older config files." },
    { "selection_mode_instance_cycle",
      "Each strip's V-Pot walks only the SSL-mapped or learned instances "
      "on that track, so Strip Mode and Plug-in Mode follow along. Does "
      "nothing on a track with fewer than two." },
    { "selection_mode_dynamount",
      "The left UF8 becomes the robotic mic stands: one strip per stand, fader "
      "drives distance or left-right, V-Pot nudges rotation. Press again to go "
      "back to the mode you came from." },
    { "encoder_mode_dispatch",
      "Runs whatever the Channel Encoder's current mode says. This is the "
      "action the encoder itself carries; the modes below choose what it "
      "does." },
    { "uf1_encoder_mode_dispatch",
      "UF1. The same for the UF1's CHANNEL encoder, which keeps its own mode "
      "independently of the UF8's. Factory action of that rotation's Plain "
      "slot; its Shift slot carries Instance Cycle." },
    { "encoder_nav",
      "Channel Encoder selects the previous or next track. The home "
      "position." },
    { "encoder_nudge",
      "Channel Encoder nudges the playhead. The step size follows "
      "REAPER's own Nudge setting." },
    { "encoder_focus",
      "Channel Encoder acts as a mouse wheel under the cursor, so it "
      "scrolls whatever you are pointing at." },
    { "encoder_markers",
      "Channel Encoder jumps to the previous or next marker." },
    { "encoder_bank_by_1",
      "Channel Encoder banks the surface one strip at a time instead of "
      "eight." },
    { "encoder_last_param",
      "Channel Encoder drives the parameter you last touched, wherever it "
      "lives." },
    { "encoder_instance",
      "Channel Encoder walks the SSL-mapped or learned instances on the "
      "focused track." },
    { "encoder_fx_cycle",
      "Channel Encoder walks EVERY FX on the focused track, with no "
      "instance filter." },
    { "encoder_fx_scroll_all",
      "As FX Cycle, but at the end of a track's chain it carries on into "
      "the next track's." },
    { "encoder_instance_scroll_all",
      "As Instance Cycle, but at the end of a track's chain it carries on "
      "into the next track's." },
    { "encoder_fx_move",
      "Channel Encoder moves the active FX up or down inside the focused "
      "track's chain. Stops at the ends." },
    { "encoder_cs_cycle",
      "Channel Encoder steps the active Channel Strip through your "
      "favourites, carrying shared values across each swap." },
    { "encoder_bc_cycle",
      "Channel Encoder steps the active Bus Compressor through your "
      "favourites." },
    { "encoder_fav_cycle",
      "Channel Encoder steps through favourites of whichever class you "
      "last worked on, Channel Strip or Bus Compressor." },
    { "encoder_selset_cycle",
      "Channel Encoder walks the Selection Sets that have something in "
      "them, off included." },
    { "select_relative",
      "Encoder action. Selects the previous or next track." },
    { "track_scroll",
      "Encoder action. Scrolls the track view without changing the "
      "selection." },
    { "track_select_range",
      "Encoder action. Extends the selection to the neighbouring track, "
      "the way Shift with the arrow keys does." },
    { "playhead_nudge",
      "Encoder action. Nudges the playhead by REAPER's own Nudge setting." },
    { "mouse_scroll",
      "Encoder action. Sends a mouse wheel to whatever sits under the "
      "cursor." },
    { "instance_cycle",
      "Encoder action. Walks the instances of the FOCUSED CLASS on the "
      "current track." },
    { "fx_cycle",
      "Encoder action. Walks EVERY FX on the focused track, not just the "
      "focused class." },
    { "fx_scroll_all",
      "Encoder action, across tracks: at the end of one chain it "
      "continues into the next track's." },
    { "instance_scroll_all",
      "Encoder action, across tracks: at the end of one chain it "
      "continues into the next track's instances." },
    { "fx_move",
      "Encoder action. Moves the active FX up or down inside its track's "
      "chain." },
    { "cs_cycle",
      "Encoder action. Steps the active Channel Strip through your "
      "favourites." },
    { "bc_cycle",
      "Encoder action. Steps the active Bus Compressor through your "
      "favourites." },
    { "fav_cycle",
      "Encoder action. Steps through favourites of whichever class you "
      "last worked on." },
    { "selset_cycle",
      "Encoder action. Walks the Selection Sets that have something in "
      "them. Leaves the Channel Encoder Mode free for something else." },
    { "focus_set_scroll",
      "Encoder action. Scrolls through the Focus Set's members." },
    { "bc_track_scroll",
      "Encoder action, UC1. Moves the Bus Compressor's anchor track "
      "without changing the selection." },
    { "bc_track_scroll_select",
      "Encoder action, UC1. Moves the Bus Compressor's anchor track AND "
      "selects it." },
    { "instance_next",
      "Next instance of the focused class on the current track. Wraps "
      "around." },
    { "instance_prev",
      "Previous instance of the focused class on the current track. Wraps "
      "around." },
    { "plugin_bypass",
      "Bypasses or un-bypasses the ACTIVE FX, the one the cycle cursor "
      "points at. The LED is lit while it is bypassed." },
    { "plugin_offline",
      "Takes the ACTIVE FX offline or back online. Offline frees its CPU "
      "and its state entirely." },
    { "plugin_preset_next",
      "Next preset on the ACTIVE FX." },
    { "plugin_preset_prev",
      "Previous preset on the ACTIVE FX." },
    { "plugin_preset_cycle",
      "Encoder action. Scrolls the ACTIVE FX's presets." },
    { "plugin_move_up",
      "Moves the ACTIVE FX one visible slot up its track's chain. Slides "
      "into empty slots and reorders past real ones; the cursor follows "
      "so the next press still targets it." },
    { "plugin_move_down",
      "Moves the ACTIVE FX one visible slot down its track's chain. The "
      "cursor follows the plug-in." },
    { "show_focused_plugin_gui",
      "Opens or closes the floating window of the focused instance on the "
      "focused track." },
    { "show_fx_chain",
      "Opens or closes the focused track's FX chain window." },
    { "close_all_fx_guis",
      "Closes every floating FX window and every chain window in the "
      "project. The tidy-up after a long session of opening things." },
    { "domain_cs",
      "Points the surfaces at the CHANNEL STRIP on the focused track and "
      "latches the soft-keys to it." },
    { "domain_bc",
      "Points the surfaces at the BUS COMPRESSOR on the focused track and "
      "latches the soft-keys to it." },
    { "cs_copy_own_toggle",
      "Whether switching a Channel Strip favourite carries the current "
      "values across or restores that favourite's own saved settings. Lit "
      "means own settings." },
    { "bc_copy_own_toggle",
      "Whether switching a Bus Compressor favourite carries the current "
      "values across or restores its own saved settings. Lit means own "
      "settings." },
    { "fav_copy_own_toggle",
      "The same copy-or-own switch, for whichever class you last worked "
      "on." },
    { "touch_to_learn_toggle",
      "Arms learning without the HUD: touch a control on the surface, it "
      "blinks, then wiggle a plug-in parameter to bind the two. Stays "
      "armed for the next control until you switch it off." },
    { "learn_hud_toggle",
      "Shows or hides the Learn HUD, the on-screen map of the focused "
      "plug-in's assignments." },
    { "rme_dim",
      "Dims TotalMix' Main output by the Dim amount set in TotalMix, or lifts "
      "the dim. The lamp follows what TotalMix reports." },
    { "rme_mono",
      "Switches TotalMix' Main output to mono and back." },
    { "rme_speaker_b",
      "Switches TotalMix' Main output between Main and Speaker B." },
    { "rme_talkback",
      "Talkback in TotalMix, on or off." },
    { "rme_ext_in",
      "Switches TotalMix' Main output to the external input and back." },
    { "rme_mute_fx",
      "Mutes TotalMix' reverb and echo on the Main output, or lets them through "
      "again. The lamp follows what TotalMix reports." },
    { "rme_link_ab",
      "Links Main B's volume to Main in TotalMix' control room, or separates them. "
      "The lamp follows what TotalMix reports." },
    { "rme_durec_play",
      "Plays the current DuRec file." },
    { "rme_durec_pause",
      "Pauses DuRec." },
    { "rme_durec_stop",
      "Stops DuRec." },
    { "rme_durec_record",
      "Starts a DuRec recording." },
    { "rme_durec_next",
      "Goes to the next DuRec file." },
    { "rme_durec_previous",
      "Goes to the previous DuRec file." },
    { "rme_fader_main",
      "Puts TotalMix' Main output on the UF1 fader in the RME side-car. The "
      "lamp is lit while Main is on the fader." },
    { "rme_row_input",
      "Puts TotalMix' input row on the surfaces. The lamp is lit while it is there." },
    { "rme_row_playback",
      "Puts TotalMix' playback row on the surfaces. The lamp is lit while it is there." },
    { "rme_row_output",
      "Puts TotalMix' output row on the surfaces. The lamp is lit while it is there." },
    { "rme_row_fx",
      "Puts reverb and echo on the surfaces. The lamp is lit while they are there." },
    { "rme_ask_again",
      "Asks TotalMix for its whole state again, as the button Ask TotalMix "
      "again on ORC's General page does. For when faders or switches do not "
      "follow after TotalMix was started." },
    { "uf1_rme",
      "Switches the UF1 to the RME side-car and back, the same as SHIFT + MODE, "
      "RME. Does nothing until ORC is set up." },
    { "rme_show_window",
      "Shows or hides the TotalMix window. TotalMix says nothing about its own "
      "window, so the lamp is what we last sent." },
    { "obs_record_toggle",
      "Starts or stops the recording in OBS. The lamp follows what OBS "
      "reports, so it lights when OBS is really running, not when the key "
      "was pressed." },
    { "obs_record_pause",
      "Pauses the OBS recording, or lets it run on. The file stays one "
      "file." },
    { "obs_chapter_marker",
      "Drops a chapter mark into the recording OBS is writing, so the take "
      "is findable in the edit. OBS numbers them." },
    { "obs_scene_recall",
      "Switches OBS to scene `param` (1 for the first in OBS's list). Lit "
      "while that scene is the one on air." },
    { "sticky_pot_get_next",
      "Arms the pin: the next plug-in parameter you touch becomes that "
      "track's V-Pot pin. Pressing the V-Pot while armed clears it "
      "instead." },
    { "sticky_pot_pair",
      "Arms the pairing: the next plug-in parameter you touch joins the "
      "pin on its own track, so one pot moves both. Counter-running "
      "until you change the ratio in Settings." },
    { "sticky_pot_toggle",
      "Suspends or resumes every pinned parameter at once. The pins "
      "themselves are kept." },
    { "selset_recall",
      "Recalls Selection Set `param` (1 to 8). Firing the set that is "
      "already active switches the filter off." },
    { "selset_save",
      "Snapshots the current REAPER track selection into slot `param` (1 "
      "to 8)." },
    { "focus_set_add",
      "Adds the selected tracks to the Focus Set, and pins it if it was "
      "not pinned. Members stick to the leftmost strips; nothing is "
      "hidden." },
    { "focus_set_remove",
      "Removes the selected tracks from the Focus Set. Leaves the pin as "
      "it is." },
    { "focus_set_toggle",
      "Adds the selected tracks to the Focus Set, or removes them if they "
      "are already in it. Pins the set when something goes in." },
    { "focus_set_replace",
      "Replaces the whole Focus Set with the current selection, and pins "
      "it." },
    { "focus_set_clear",
      "Empties the Focus Set." },
    { "focus_set_pin",
      "Pins the Focus Set, or releases it. While pinned its members hold "
      "the leftmost strips. This is the only action that un-pins." },
    { "focus_set_toggle_uf1_channel",
      "Puts the channel the UF1 is showing into the Focus Set, or takes "
      "it back out. Pins the set when it goes in. The UF1's SOFT key "
      "carries this by default." },
    { "focus_scope_cycle",
      "Steps where the Focus Set pin applies: Both surfaces, UF1 only, "
      "UF8 only." },
    { "focus_scope_both",
      "The Focus Set pin applies to both surfaces." },
    { "focus_scope_uf1",
      "The Focus Set pin applies to the UF1 only." },
    { "focus_scope_uf8",
      "The Focus Set pin applies to the UF8 only." },
    { "param_group_remove_all",
      "Takes the selected tracks out of every parameter group." },
    { "multi_select_as_temp_group_toggle",
      "While on, selecting several tracks behaves like a temporary "
      "parameter group without setting one up." },
    { "selection_clear_all",
      "Deselects every track in the project." },
    { "tracks_arm_all",
      "Arms every track for recording, or unarms them all if they already "
      "are. REAPER's own action only arms." },
    { "track_polarity_toggle",
      "Flips the polarity of the selected tracks, or of the focused track "
      "when none is selected. The key lights while the focused track's "
      "polarity is inverted." },
    { "ripple_cycle",
      "Steps ripple editing on: off, one track, all tracks. On a soft-key "
      "of the UF1 or UF8 the LED shows which: the inactive colour, the active "
      "colour, red." },
    { "automation_zero_all",
      "Puts every track's automation mode back to Trim/Read." },
    { "folder_mode",
      "The surface shows folder parents only. Long-pressing SEL on a "
      "parent spills its children." },
    { "show_only_selected",
      "The surface shows only the selected tracks." },
    { "vca_mode",
      "The surface shows only the VCA leads that follow no other VCA. "
      "Long-pressing SEL on a lead spills its followers." },
    { "vca_spill_selected",
      "Spills the selected track's VCA, in any mode: the lead on the "
      "left, its followers after it. On the spilled lead again, it leaves." },
    { "vca_spill_exit",
      "Leaves the VCA spill and goes back to the bank you were on." },
    { "strip_spill",
      "Long SEL by default. In Folder Mode it opens or closes a folder, in "
      "VCA Mode it spills a VCA lead, and during a VCA spill it moves "
      "through the levels. On SEL it acts on that strip's track, elsewhere "
      "on the selected track." },
    { "tcp_follows_selection_toggle",
      "Whether REAPER's track panel scrolls to follow what you select on "
      "the surface." },
    { "bank_follows_selection_toggle",
      "Whether the bank follows a track you select in REAPER. Off, the UF8 "
      "stays on its tracks; selecting on the surface still banks." },
    { "surface_mirror_tcp",
      "The surfaces show what the TRACK panel shows, hidden tracks "
      "included." },
    { "surface_mirror_mcp",
      "The surfaces show what the MIXER shows." },
    { "bank_left",
      "Banks the surface left by a full window. In UF8 Plug-in Mode it "
      "steps the fader bank instead, for plug-ins with more than eight "
      "controls." },
    { "bank_right",
      "Banks the surface right by a full window. In UF8 Plug-in Mode it "
      "steps the fader bank instead." },
    { "bank_by_1_left",
      "Banks the surface left by ONE strip. In a routing view it pages "
      "one send instead." },
    { "bank_by_1_right",
      "Banks the surface right by ONE strip. In a routing view it pages "
      "one send instead." },
    { "page_left",
      "Previous soft-key bank." },
    { "page_right",
      "Next soft-key bank." },
    { "softkey_set_engage",
      "Engages one of the nine Soft-Key Sets by NUMBER, given as the "
      "action's parameter. The Quick key is one way into a set; this is the "
      "other, so a set can sit on any key, foot-switch or Stream Deck tile." },
    { "hue_all_off",
      "Turns every lamp Rea-Sixty knows about off in one press." },
    { "hue_rec_light",
      "The recording light. Before it goes red it reads every lamp it is "
      "about to touch, and puts them back when the take ends." },
    { "hue_scene_recall",
      "Recalls the Hue scene given as the parameter, 1 to 8. It always "
      "recalls statically - for a scene that keeps moving, bind Hue: start "
      "scene dynamically instead." },
    { "hue_scene_recall_dynamic",
      "Starts the Hue scene given as the parameter, 1 to 8, and lets it keep "
      "moving rather than landing on one still state." },
    { "dynamount_preset_recall",
      "Drives every DynaMount stand to the preset given as the parameter, 1 to "
      "8. Stands the preset does not know stay where they are." },
    { "dynamount_preset_store",
      "Stores where every DynaMount stand is now into the preset given as the "
      "parameter, 1 to 8, over whatever was there." },
    { "selection_mode_totalmix",
      "The left UF8 becomes eight TotalMix channels of the row the UF1 shows, "
      "with ORC installed. Press again to go back to the mode you came from." },
    { "selection_mode_hue",
      "The left UF8 becomes the lamps: one strip per lamp, fader is "
      "brightness, V-Pot the colour, SEL picks which lamp. Press again to go "
      "back to the mode you came from." },
    { "uf1_hue",
      "Puts the UF1's own controls on the lamps - its V-Pots take the three "
      "axes, so the light is adjustable without the UF8." },
    { "softkey_bank_select",
      "Picks a soft-key bank outright: param 0 is V-POT, 1 to 5 are the "
      "numbered banks. Also clears the Pan override." },
    { "ssl_softkey",
      "Fires the SSL soft-key at position `param` (0 to 7) in whatever "
      "bank is showing, so the row changes meaning as you step banks." },
    { "master_pin_strip1",
      "UF8. Parks the Master bus on physical strip 1. Firing it again "
      "releases it." },
    { "master_pin_strip8",
      "UF8. Parks the Master bus on physical strip 8. Firing it again "
      "releases it." },
    { "send_this",
      "UF8/UC1. The eight strips leave the track bank and become the "
      "focused track's first eight SENDS. Param 0 puts them on the "
      "faders, 1 on the V-Pots. Nothing on a one-strip surface." },
    { "recv_this",
      "UF8/UC1. The eight strips leave the track bank and become the "
      "focused track's first eight RECEIVES. Param 0 puts them on the "
      "faders, 1 on the V-Pots. Nothing on a one-strip surface." },
    { "marker_overlay_toggle",
      "Turns the UF8's strips into a jump panel for markers AND regions." },
    { "marker_overlay_markers_only_toggle",
      "As Nav Mode, showing markers only, with no drilling into regions." },
    { "marker_overlay_regions_only_toggle",
      "As Nav Mode, showing regions only, with no drilling in." },
    { "focused_panel_toggle",
      "Shows or hides the frameless focused-track panel over the Arrange "
      "view." },
    { "mode_banner_toggle",
      "Whether a banner flashes on screen when the Selection or Encoder "
      "mode changes." },
    { "brightness_leds_up",
      "Button LEDs one step brighter, on every connected surface." },
    { "brightness_leds_down",
      "Button LEDs one step dimmer." },
    { "brightness_lcds_up",
      "Displays one step brighter." },
    { "brightness_lcds_down",
      "Displays one step dimmer." },
    { "brightness_both_up",
      "LEDs and displays together, one step brighter." },
    { "brightness_both_down",
      "LEDs and displays together, one step dimmer." },
    { "media_play_pause",
      "The computer's play/pause key: starts or stops whatever plays, "
      "Spotify, Music or a browser." },
    { "media_next",
      "The computer's next-track key." },
    { "media_previous",
      "The computer's previous-track key." },
    { "media_volume_up",
      "The computer's volume-up key." },
    { "media_volume_down",
      "The computer's volume-down key." },
    { "media_mute",
      "The computer's mute key." },
    { "daw_slot_1",
      "ORC. The UF8 shows the DAW on bridge slot 1, if one is connected there." },
    { "daw_slot_2",
      "ORC. The UF8 shows the DAW on bridge slot 2, if one is connected there." },
    { "daw_slot_3",
      "ORC. The UF8 shows the DAW on bridge slot 3, if one is connected there." },
    { "daw_slot_cycle",
      "ORC. The UF8 shows the next connected DAW on the bridge." },
    { "sleep_now",
      "Darkens every connected surface at once. Press again, or touch "
      "anything on any surface, to bring them back; that first press or "
      "turn only wakes and does nothing else." },
    { "mod_shift",
      "Holds the Shift modifier while pressed, so other keys fire their "
      "Shift assignment. Double-clicking latches it on; the next press "
      "releases it. Param 1 makes it a plain toggle." },
    { "mod_cmd",
      "Holds the Cmd modifier while pressed. Param 1 makes it a toggle "
      "instead." },
    { "mod_ctrl",
      "Holds the Ctrl modifier while pressed. Param 1 makes it a toggle "
      "instead." },
    { "jog_mode_cycle",
      "UF1. Steps the jog wheel through its seven modes." },
    { "jog_mode_playhead",
      "UF1. The jog wheel moves the playhead." },
    { "jog_mode_scrub",
      "UF1. The jog wheel scrubs the audio." },
    { "jog_mode_items",
      "UF1. The jog wheel works on media items." },
    { "jog_mode_envelope",
      "UF1. The jog wheel works on envelope points." },
    { "jog_mode_razor",
      "UF1. The jog wheel works on razor selections." },
    { "jog_mode_fades",
      "UF1. The jog wheel sets fade length. Which fade is decided by the "
      "edge you aimed at and what lies next to it." },
    { "jog_mode_lanes",
      "UF1. The jog wheel steps through the fixed lanes of the selected track, "
      "one lane playing at a time." },
    { "jog_mode_user1",
      "UF1. The jog wheel fires the actions you gave your own jog mode 1, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "jog_mode_user2",
      "UF1. The jog wheel fires the actions you gave your own jog mode 2, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "jog_mode_user3",
      "UF1. The jog wheel fires the actions you gave your own jog mode 3, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "jog_mode_user4",
      "UF1. The jog wheel fires the actions you gave your own jog mode 4, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "jog_mode_user5",
      "UF1. The jog wheel fires the actions you gave your own jog mode 5, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "jog_mode_user6",
      "UF1. The jog wheel fires the actions you gave your own jog mode 6, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "jog_mode_user7",
      "UF1. The jog wheel fires the actions you gave your own jog mode 7, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "jog_mode_user8",
      "UF1. The jog wheel fires the actions you gave your own jog mode 8, under "
      "Settings, Bindings, UF1, JOG WHEEL." },
    { "encoder_lanes",
      "Channel Encoder steps through the fixed lanes of the selected track, "
      "one lane playing at a time." },
    { "lane_next",
      "Fixed lanes: play only the next lane down." },
    { "lane_prev",
      "Fixed lanes: play only the next lane up." },
    { "lane_ab",
      "Fixed lanes: back to the lanes that played before, all of them." },
    { "lane_play_all",
      "Fixed lanes: every lane plays." },
    { "lane_play_none",
      "Fixed lanes: no lane plays." },
    { "lane_play_comp",
      "Fixed lanes: only the comp lane plays." },
    { "lane_play_toggle",
      "Fixed lanes: the lane you hear joins the lanes that play, or leaves them." },
    { "lane_comp_here",
      "Fixed lanes: the lane you hear goes into the comp, over the time selection, "
      "the loop, or the item under the edit cursor." },
    { "lane_comp_paint",
      "Fixed lanes: tap to play the comp lane. Hold and turn the wheel or encoder "
      "to paint the stretch you run over into the comp; let go without turning "
      "to call it off. Set the key to Press." },
    { "lane_paint_live",
      "Fixed lanes: live comping on or off. While the song plays, every lane "
      "change cuts the comp there." },
    { "lane_comp_area_up",
      "Fixed lanes: the comp area under the edit cursor takes the lane above." },
    { "lane_comp_area_down",
      "Fixed lanes: the comp area under the edit cursor takes the lane below." },
    { "lane_loop_here",
      "Fixed lanes: loop a few seconds centred on the cut nearest the edit cursor, "
      "and switch repeat on. How long is set with the UF1's jog object Lanes." },
    { "lane_edge_prev",
      "Fixed lanes: edit cursor to the previous comp-area or item edge." },
    { "lane_edge_next",
      "Fixed lanes: edit cursor to the next comp-area or item edge." },
    { "jog_razor_whole",
      "Razor mode: aim at the whole razor area rather than one edge." },
    { "jog_razor_left",
      "Razor mode: aim at the left edge, which is then what the wheel "
      "moves." },
    { "jog_razor_right",
      "Razor mode: aim at the right edge." },
    { "jog_razor_top",
      "Razor mode: aim at the top edge." },
    { "jog_razor_bottom",
      "Razor mode: aim at the bottom edge." },
    { "jog_env_point_prev",
      "Envelope mode: move to the previous point." },
    { "jog_env_point_next",
      "Envelope mode: move to the next point." },
    { "jog_env_point_prev_add",
      "Envelope mode: previous point, adding it to the selection." },
    { "jog_env_point_next_add",
      "Envelope mode: next point, adding it to the selection." },
    { "jog_env_lane_up",
      "Envelope mode: move to the lane above." },
    { "jog_env_lane_down",
      "Envelope mode: move to the lane below." },
    { "jog_env_target_toggle",
      "Envelope mode: whether the wheel edits the selected points or "
      "moves the playhead." },
    { "jog_item_prev",
      "Items mode: move to the previous item." },
    { "jog_item_next",
      "Items mode: move to the next item." },
    { "jog_item_prev_add",
      "Items mode: previous item, adding it to the selection." },
    { "jog_item_next_add",
      "Items mode: next item, adding it to the selection." },
    { "jog_item_track_up",
      "Items mode: move to the item on the track above." },
    { "jog_item_track_down",
      "Items mode: move to the item on the track below." },
    { "jog_item_track_up_add",
      "Items mode: item on the track above, adding it to the selection." },
    { "jog_item_track_down_add",
      "Items mode: item on the track below, adding it to the selection." },
    { "jog_fade_left",
      "Fades mode: aim at the fade-in, or step to the previous item when "
      "the cross is set to walk." },
    { "jog_fade_right",
      "Fades mode: aim at the fade-out, or step to the next item when the "
      "cross is set to walk." },
    { "jog_fade_up",
      "Fades mode: next fade shape, or the item above when the cross is "
      "set to walk." },
    { "jog_fade_down",
      "Fades mode: previous fade shape, or the item below when the cross "
      "is set to walk." },
    { "jog_fade_left_add",
      "Fades mode: as fade-in / previous item, adding to the selection." },
    { "jog_fade_right_add",
      "Fades mode: as fade-out / next item, adding to the selection." },
    { "jog_fade_up_add",
      "Fades mode: as next shape / item above, adding to the selection." },
    { "jog_fade_down_add",
      "Fades mode: as previous shape / item below, adding to the "
      "selection." },
    { "jog_fade_nav_toggle",
      "Fades mode: whether the nav cross aims at fades or walks between "
      "items." },
    { "jog_fade_follow_toggle",
      "Fades mode: whether the view follows the fade you are working on. "
      "Switching it off restores the view you had." },
    { "jog_fade_xfade_editor_toggle",
      "Fades mode: whether REAPER's crossfade editor comes up while the edge "
      "you aim at is a crossfade. It closes again on a plain fade." },
    { "jog_zoom_selection",
      "Zooms to the current selection, and back out on a second press." },
    { "jog_content_drag",
      "One key, two jobs, and the wheel decides which. Hold it and turn, and "
      "you drag: the razor's content, or the items, dropped on release with "
      "the trim and crossfade a mouse drop would do. Press and release "
      "WITHOUT turning, and it zooms to what is selected instead, across and "
      "down; press again to come back. Always set to Hold, because the "
      "release is where the choice is made." },
    { "jog_nav_left",
      "The collective nav-cross action from before the cross became "
      "bindable per mode. Kept so older configs keep working; bind the "
      "per-mode actions instead." },
    { "jog_nav_right",
      "The collective nav-cross action from before the cross became "
      "bindable per mode. Kept for older configs." },
    { "jog_nav_up",
      "The collective nav-cross action from before the cross became "
      "bindable per mode. Kept for older configs." },
    { "jog_nav_down",
      "The collective nav-cross action from before the cross became "
      "bindable per mode. Kept for older configs." },
    { "jog_nav_center",
      "The collective nav-cross centre from before the cross became "
      "bindable per mode. Kept for older configs." },
    { "zoom_up",
      "Zoom in vertically." },
    { "zoom_down",
      "Zoom out vertically." },
    { "zoom_left",
      "Zoom out horizontally." },
    { "zoom_right",
      "Zoom in horizontally." },
    { "zoom_center",
      "Zoom to fit the whole project." },
    { "fx_param_inc",
      "Steps one learned FX-Learn slot up on the focused track's plug-in. "
      "The slot, step size and wrap are set in the picker; the slot's own "
      "range and curve apply." },
    { "fx_param_dec",
      "Steps one learned FX-Learn slot down. Same settings as step up, "
      "opposite direction." },
    { "__reaper_action__",
      "Internal. Carries a plain REAPER action id; the picker offers "
      "those through the Native list instead." },
};

// Name FAMILIES, matched on the prefix after the exact table misses. Order
// matters where one prefix contains another: the longer, more specific entry
// (auto_off_global) has to come before the shorter one (auto_off), which is why
// this is an ordered list and not a map.
static const BuiltinDoc kBuiltinDocPrefixes[] = {
    { "send_all_",
      "UF8/UC1. All eight strips show the SAME send number, one per "
      "banked track, instead of the tracks themselves. Param 0 puts them "
      "on the faders, 1 on the V-Pots." },
    { "recv_all_",
      "UF8/UC1. All eight strips show the SAME receive number, one per "
      "banked track. Param 0 puts them on the faders, 1 on the V-Pots." },
    { "switch_cs_",
      "Replaces the active Channel Strip with this favourite, on every "
      "selected track, or on the focused one if nothing is selected." },
    { "copy_cs_",
      "Inserts this Channel Strip favourite BELOW the active one with the "
      "same settings and bypasses the original, so you can A/B them." },
    { "switch_bc_",
      "Replaces the active Bus Compressor with this favourite, on every "
      "selected track, or on the focused one if nothing is selected." },
    { "copy_bc_",
      "Inserts this Bus Compressor favourite BELOW the active one with "
      "the same settings and bypasses the original." },
    { "switch_fav_",
      "Replaces the active plug-in with this favourite, using whichever "
      "class you last worked on. Lit when that favourite is already the "
      "one on the track." },
    { "copy_fav_",
      "Inserts this favourite below the active plug-in with the same "
      "settings and bypasses the original, using whichever class you last "
      "worked on." },
    { "param_group_add_",
      "Adds every selected track to this parameter group." },
    { "param_group_clear_",
      "Strips every track in the project of membership in this parameter "
      "group." },
    { "param_group_toggle_",
      "Switches this parameter group on or off. The LED is lit while it "
      "is active." },
    { "layer_select_",
      "Switches the surface to this binding layer." },
    { "softkey_bank_",
      "Picks this soft-key bank directly. Bank 0 is the V-POT row." },
    { "ssl_bank_",
      "Focuses one fixed parameter of this SSL bank, whatever the current "
      "PAGE bank is. The picker names the parameter." },
    { "auto_off_global",
      "Forces EVERY track to automation Off, overriding their own modes." },
    { "auto_read_global",
      "Forces every track to automation Read." },
    { "auto_write_global",
      "Forces every track to automation Write." },
    { "auto_trim_global",
      "Forces every track to automation Trim." },
    { "auto_latch_global",
      "Forces every track to automation Latch." },
    { "auto_latch_prv_global",
      "Forces every track to automation Latch Preview." },
    { "auto_touch_global",
      "Forces every track to automation Touch." },
    { "auto_off",
      "Sets the selected tracks to automation Off." },
    { "auto_read",
      "Sets the selected tracks to automation Read." },
    { "auto_write",
      "Sets the selected tracks to automation Write." },
    { "auto_trim",
      "Sets the selected tracks to automation Trim." },
    { "auto_latch_prv",
      "Sets the selected tracks to automation Latch Preview." },
    { "auto_latch",
      "Sets the selected tracks to automation Latch. The LED also reports "
      "Latch Preview, which shares the lamp." },
    { "auto_touch",
      "Sets the selected tracks to automation Touch." },
    { "uf1_view_",
      "Puts the UF1 straight into that mode. Bindable from any surface, "
      "so one key per mode beats cycling through all four." },
};

// Default soft-key label per builtin — the name that fills the Label field
// when an action is assigned and the user has not typed one. Twelve characters,
// which is the surface's cap; a family shares a prefix (Enc / UF1 / UF8 / Hue /
// Zoom) so eight of them side by side stay readable. The jog cross is the one
// family without one: there the OBJECT is the information (Item / Point / Razor
// / Fade) and a prefix would not leave room for it. Frank curated the list,
// 2026-09-02.
//
// ⚠ EVERY NEW BUILTIN NEEDS A LINE HERE. Without one the Label field stays
// empty and the key ships nameless, which is what this table exists to stop.
struct BuiltinLabel { const char* name; const char* label; };
static const BuiltinLabel kBuiltinLabels[] = {
    { "auto_latch", "Latch" },
    { "auto_latch_global", "Latch All" },
    { "auto_latch_prv", "Latch Prv" },
    { "auto_latch_prv_global", "LatchPrv All" },
    { "auto_off", "Off" },
    { "auto_off_global", "Off All" },
    { "auto_read", "Read" },
    { "auto_read_global", "Read All" },
    { "auto_touch", "Touch" },
    { "auto_touch_global", "Touch All" },
    { "auto_trim", "Trim" },
    { "auto_trim_global", "Trim All" },
    { "auto_write", "Write" },
    { "auto_write_global", "Write All" },
    { "automation_zero_all", "Auto Clear" },
    { "bank_by_1_left", "Bank <1" },
    { "bank_by_1_right", "Bank >1" },
    { "bank_left", "Bank <" },
    { "bank_right", "Bank >" },
    { "bc_copy_own_toggle", "BC Copy/Own" },
    { "bc_cycle", "BC Cycle" },
    { "bc_track_scroll", "BC Scroll" },
    { "bc_track_scroll_select", "BC Scrl Sel" },
    { "brightness_both_down", "Bright -" },
    { "brightness_both_up", "Bright +" },
    { "brightness_lcds_down", "LCD -" },
    { "brightness_lcds_up", "LCD +" },
    { "brightness_leds_down", "LED -" },
    { "brightness_leds_up", "LED +" },
    { "close_all_fx_guis", "Close All" },
    { "copy_bc_1", "Copy BC 1" },
    { "copy_bc_2", "Copy BC 2" },
    { "copy_bc_3", "Copy BC 3" },
    { "copy_bc_4", "Copy BC 4" },
    { "copy_bc_5", "Copy BC 5" },
    { "copy_bc_6", "Copy BC 6" },
    { "copy_bc_7", "Copy BC 7" },
    { "copy_bc_8", "Copy BC 8" },
    { "copy_cs_1", "Copy CS 1" },
    { "copy_cs_2", "Copy CS 2" },
    { "copy_cs_3", "Copy CS 3" },
    { "copy_cs_4", "Copy CS 4" },
    { "copy_cs_5", "Copy CS 5" },
    { "copy_cs_6", "Copy CS 6" },
    { "copy_cs_7", "Copy CS 7" },
    { "copy_cs_8", "Copy CS 8" },
    { "copy_fav_1", "Copy Fav 1" },
    { "copy_fav_2", "Copy Fav 2" },
    { "copy_fav_3", "Copy Fav 3" },
    { "copy_fav_4", "Copy Fav 4" },
    { "copy_fav_5", "Copy Fav 5" },
    { "copy_fav_6", "Copy Fav 6" },
    { "copy_fav_7", "Copy Fav 7" },
    { "copy_fav_8", "Copy Fav 8" },
    { "cs_copy_own_toggle", "CS Copy/Own" },
    { "cs_cycle", "CS Cycle" },
    { "domain_bc", "SSL BC Row" },
    { "domain_cs", "SSL CS Row" },
    { "encoder_bank_by_1", "Enc Bank 1" },
    { "encoder_bc_cycle", "Enc BC Cyc" },
    { "encoder_cs_cycle", "Enc CS Cyc" },
    { "encoder_fav_cycle", "Enc Fav Cyc" },
    { "encoder_focus", "Enc Wheel" },
    { "encoder_fx_cycle", "Enc FX Cyc" },
    { "encoder_fx_move", "Enc FX Move" },
    { "encoder_fx_scroll_all", "Enc FXScroll" },
    { "encoder_instance", "Enc Instance" },
    { "encoder_instance_scroll_all", "Enc InstScrl" },
    { "encoder_last_param", "Enc LastPrm" },
    { "encoder_markers", "Enc Markers" },
    { "encoder_mode_dispatch", "Enc Dispatch" },
    { "uf1_encoder_mode_dispatch", "UF1 Enc Disp" },
    { "encoder_nav", "Enc Nav" },
    { "encoder_nudge", "Enc Nudge" },
    { "encoder_selset_cycle", "Enc Selset" },
    { "fav_copy_own_toggle", "Fav Cpy/Own" },
    { "fav_cycle", "Fav Cycle" },
    { "flip", "Flip" },
    { "focus_scope_both", "Focus Both" },
    { "focus_scope_cycle", "Focus Scope" },
    { "focus_scope_uf1", "Focus UF1" },
    { "focus_scope_uf8", "Focus UF8" },
    { "focused_panel_toggle", "Focus Panel" },
    { "folder_mode", "Folder Mode" },
    { "vca_mode", "VCA Mode" },
    { "vca_spill_selected", "VCA Spill" },
    { "vca_spill_exit", "VCA Exit" },
    { "strip_spill", "Spill" },
    { "fx_cycle", "FX Cycle" },
    { "fx_move", "FX Move" },
    { "fx_param_dec", "Param -" },
    { "fx_param_inc", "Param +" },
    { "fx_scroll_all", "FX Scroll" },
    { "home", "Home (clear)" },
    { "hue_all_off", "Hue Off" },
    { "hue_rec_light", "Hue RecLight" },
    { "hue_scene_recall", "Hue Scene" },
    { "hue_scene_recall_dynamic", "Hue ScnDyn" },
    { "instance_cycle", "Inst Cycle" },
    { "instance_next", "Inst Next" },
    { "instance_prev", "Inst Prev" },
    { "instance_scroll_all", "Inst Scroll" },
    { "jog_content_drag", "Drag/Zoom" },
    { "jog_env_lane_down", "Lane Down" },
    { "jog_env_lane_up", "Lane Up" },
    { "jog_env_point_next", "Point >" },
    { "jog_env_point_next_add", "Point > Add" },
    { "jog_env_point_prev", "Point <" },
    { "jog_env_point_prev_add", "Point < Add" },
    { "jog_env_target_toggle", "Env Target" },
    { "jog_fade_down", "Fade Down" },
    { "jog_fade_down_add", "FadeDwn Add" },
    { "jog_fade_follow_toggle", "Fade Follow" },
    { "jog_fade_xfade_editor_toggle", "XFade Edit" },
    { "jog_fade_left", "Fade <" },
    { "jog_fade_left_add", "Fade < Add" },
    { "jog_fade_nav_toggle", "Fade Nav" },
    { "jog_fade_right", "Fade >" },
    { "jog_fade_right_add", "Fade > Add" },
    { "jog_fade_up", "Fade Up" },
    { "jog_fade_up_add", "FadeUp Add" },
    { "jog_item_next", "Item >" },
    { "jog_item_next_add", "Item > Add" },
    { "jog_item_prev", "Item <" },
    { "jog_item_prev_add", "Item < Add" },
    { "jog_item_track_down", "Item Down" },
    { "jog_item_track_down_add", "ItemDwn Add" },
    { "jog_item_track_up", "Item Up" },
    { "jog_item_track_up_add", "ItemUp Add" },
    { "jog_mode_cycle", "Jog Mode" },
    { "jog_mode_envelope", "Jog Env" },
    { "jog_mode_fades", "Jog Fades" },
    { "jog_mode_lanes", "Jog Lanes" },
    { "jog_mode_user1", "Jog Usr1" },
    { "jog_mode_user2", "Jog Usr2" },
    { "jog_mode_user3", "Jog Usr3" },
    { "jog_mode_user4", "Jog Usr4" },
    { "jog_mode_user5", "Jog Usr5" },
    { "jog_mode_user6", "Jog Usr6" },
    { "jog_mode_user7", "Jog Usr7" },
    { "jog_mode_user8", "Jog Usr8" },
    { "encoder_lanes", "Enc Lanes" },
    { "lane_next", "Lane Next" },
    { "lane_prev", "Lane Prev" },
    { "lane_ab", "Lane A/B" },
    { "lane_play_all", "Lanes All" },
    { "lane_play_none", "Lanes None" },
    { "lane_play_comp", "Lane Comp" },
    { "lane_play_toggle", "Lane +/-" },
    { "lane_comp_here", "Comp Here" },
    { "lane_comp_paint", "Paint/Comp" },
    { "lane_paint_live", "Live Comp" },
    { "lane_comp_area_up", "Area Up" },
    { "lane_comp_area_down", "Area Down" },
    { "lane_loop_here", "Lane Loop" },
    { "lane_edge_prev", "Lane Edge <" },
    { "lane_edge_next", "Lane Edge >" },
    { "jog_mode_items", "Jog Items" },
    { "jog_mode_playhead", "Jog Playhd" },
    { "jog_mode_razor", "Jog Razor" },
    { "jog_mode_scrub", "Jog Scrub" },
    { "jog_nav_center", "Jog Centre" },
    { "jog_nav_down", "Jog Down" },
    { "jog_nav_left", "Jog Left" },
    { "jog_nav_right", "Jog Right" },
    { "jog_nav_up", "Jog Up" },
    { "jog_razor_bottom", "Razor Btm" },
    { "jog_razor_left", "Razor <" },
    { "jog_razor_right", "Razor >" },
    { "jog_razor_top", "Razor Top" },
    { "jog_razor_whole", "Razor All" },
    { "jog_zoom_selection", "Zoom Sel" },
    { "layer_select_1", "Layer 1" },
    { "layer_select_2", "Layer 2" },
    { "layer_select_3", "Layer 3" },
    { "learn_hud_toggle", "Learn HUD" },
    { "marker_overlay_markers_only_toggle", "Nav Markers" },
    { "marker_overlay_regions_only_toggle", "Nav Regions" },
    { "marker_overlay_toggle", "Nav Mode" },
    { "master_pin_strip1", "Master L" },
    { "master_pin_strip8", "Master R" },
    { "daw_slot_1", "DAW 1" },
    { "daw_slot_2", "DAW 2" },
    { "daw_slot_3", "DAW 3" },
    { "daw_slot_cycle", "Next DAW" },
    { "media_mute", "Sys Mute" },
    { "media_next", "Next" },
    { "media_play_pause", "Play" },
    { "media_previous", "Prev" },
    { "media_volume_down", "Vol -" },
    { "media_volume_up", "Vol +" },
    { "mixer_toggle", "Settings" },
    { "mod_cmd", "Cmd" },
    { "mod_ctrl", "Ctrl" },
    { "mod_shift", "Shift" },
    { "mode_banner_toggle", "Mode Banner" },
    { "mouse_scroll", "Mousewheel" },
    { "multi_select_as_temp_group_toggle", "Multi Group" },
    { "page_left", "Page <" },
    { "page_right", "Page >" },
    { "pan_force", "V-Pots Pan" },
    { "param_group_add_1", "P-Grp 1 Add" },
    { "param_group_add_2", "P-Grp 2 Add" },
    { "param_group_add_3", "P-Grp 3 Add" },
    { "param_group_add_4", "P-Grp 4 Add" },
    { "param_group_add_5", "P-Grp 5 Add" },
    { "param_group_add_6", "P-Grp 6 Add" },
    { "param_group_add_7", "P-Grp 7 Add" },
    { "param_group_add_8", "P-Grp 8 Add" },
    { "param_group_clear_1", "P-Grp 1 Clr" },
    { "param_group_clear_2", "P-Grp 2 Clr" },
    { "param_group_clear_3", "P-Grp 3 Clr" },
    { "param_group_clear_4", "P-Grp 4 Clr" },
    { "param_group_clear_5", "P-Grp 5 Clr" },
    { "param_group_clear_6", "P-Grp 6 Clr" },
    { "param_group_clear_7", "P-Grp 7 Clr" },
    { "param_group_clear_8", "P-Grp 8 Clr" },
    { "param_group_remove_all", "P-Grp RemAll" },
    { "param_group_toggle_1", "ParamGrp 1" },
    { "param_group_toggle_2", "ParamGrp 2" },
    { "param_group_toggle_3", "ParamGrp 3" },
    { "param_group_toggle_4", "ParamGrp 4" },
    { "param_group_toggle_5", "ParamGrp 5" },
    { "param_group_toggle_6", "ParamGrp 6" },
    { "param_group_toggle_7", "ParamGrp 7" },
    { "param_group_toggle_8", "ParamGrp 8" },
    { "playhead_nudge", "Nudge Cursor" },
    { "plugin_bypass", "FX Bypass" },
    { "plugin_move_down", "FX Down" },
    { "plugin_move_up", "FX Up" },
    { "plugin_offline", "FX Offline" },
    { "plugin_preset_cycle", "Preset Cyc" },
    { "plugin_preset_next", "Preset >" },
    { "plugin_preset_prev", "Preset <" },
    { "recv_all_1", "Recv 1 All" },
    { "recv_all_2", "Recv 2 All" },
    { "recv_all_3", "Recv 3 All" },
    { "recv_all_4", "Recv 4 All" },
    { "recv_all_5", "Recv 5 All" },
    { "recv_all_6", "Recv 6 All" },
    { "recv_all_7", "Recv 7 All" },
    { "recv_all_8", "Recv 8 All" },
    { "recv_this", "Track Recvs" },
    { "restart", "Restart Ext" },
    { "select_relative", "Sel Step" },
    { "selection_clear_all", "Clear Sel" },
    { "selection_mode_auto", "Automation" },
    { "dynamount_preset_recall", "Dyna Preset" },
    { "dynamount_preset_store", "Dyna Store" },
    { "selection_mode_dynamount", "DynaMount" },
    { "selection_mode_hue", "Hue Mode" },
    { "selection_mode_totalmix", "TotalMix" },
    { "selection_mode_instance", "FX Cycle" },
    { "selection_mode_instance_cycle", "Inst Cycle" },
    { "selection_mode_norm", "Select" },
    { "selection_mode_rec", "Rec Arm" },
    { "selection_mode_rec_mon", "Rec + Mon" },
    { "selset_cycle", "Cycle Sets" },
    { "selset_recall", "Recall Set" },
    { "selset_save", "Save Selset" },
    { "send_all_1", "Send 1 All" },
    { "send_all_2", "Send 2 All" },
    { "send_all_3", "Send 3 All" },
    { "send_all_4", "Send 4 All" },
    { "send_all_5", "Send 5 All" },
    { "send_all_6", "Send 6 All" },
    { "send_all_7", "Send 7 All" },
    { "send_all_8", "Send 8 All" },
    { "send_this", "Track Sends" },
    { "sleep_now", "Sleep" },
    { "show_focused_plugin_gui", "Plug-in GUI" },
    { "show_fx_chain", "FX Chain" },
    { "ripple_cycle", "Ripple" },
    { "show_only_selected", "Only Sel" },
    { "softkey_bank_1", "Set 8" },
    { "softkey_bank_2", "Set 9" },
    { "softkey_bank_3", "Set 1" },
    { "softkey_bank_4", "Set 2" },
    { "softkey_bank_5", "Set 3" },
    { "softkey_bank_6", "Set 4" },
    { "softkey_bank_7", "Set 5" },
    { "softkey_bank_8", "Set 6" },
    { "softkey_bank_9", "Set 7" },
    { "softkey_bank_select", "Bank Sel" },
    { "softkey_set_engage", "Soft-Key Set" },
    { "ssl_bank_1", "SSL Row 1" },
    { "ssl_bank_2", "SSL Row 2" },
    { "ssl_bank_3", "SSL Row 3" },
    { "ssl_bank_4", "SSL Row 4" },
    { "ssl_bank_5", "SSL Row 5" },
    { "ssl_bank_vpot", "SSL V-POT" },
    { "ssl_softkey", "SSL Soft-Key" },
    { "ssl_strip_mode_toggle", "Strip Mode" },
    { "ssl_strip_mode_toggle_with_gui", "Strip + GUI" },
    { "rme_dim", "Dim" },
    { "rme_mono", "Mono" },
    { "rme_speaker_b", "Speaker B" },
    { "rme_talkback", "Talkback" },
    { "rme_ext_in", "Ext In" },
    { "rme_mute_fx", "Mute FX" },
    { "rme_link_ab", "Link A/B" },
    { "rme_durec_play", "DuRec Play" },
    { "rme_durec_pause", "DuRec Pause" },
    { "rme_durec_stop", "DuRec Stop" },
    { "rme_durec_record", "DuRec Rec" },
    { "rme_durec_next", "DuRec Next" },
    { "rme_durec_previous", "DuRec Prev" },
    { "rme_fader_main", "Main" },
    { "rme_row_input", "Inputs" },
    { "rme_row_playback", "Playback" },
    { "rme_row_output", "Outputs" },
    { "rme_row_fx", "FX" },
    { "rme_ask_again", "Ask TMix" },
    { "rme_show_window", "TotalMix" },
    { "obs_record_toggle", "OBS Rec" },
    { "obs_record_pause", "OBS Pause" },
    { "obs_chapter_marker", "OBS Chapter" },
    { "obs_scene_recall", "OBS Scene" },
    { "sticky_pot_get_next", "Pin Sticky" },
    { "sticky_pot_pair", "Pair Sticky" },
    { "sticky_pot_toggle", "Sticky OnOff" },
    { "surface_mirror_mcp", "Mirror MCP" },
    { "surface_mirror_tcp", "Mirror TCP" },
    { "switch_bc_1", "BC 1" },
    { "switch_bc_2", "BC 2" },
    { "switch_bc_3", "BC 3" },
    { "switch_bc_4", "BC 4" },
    { "switch_bc_5", "BC 5" },
    { "switch_bc_6", "BC 6" },
    { "switch_bc_7", "BC 7" },
    { "switch_bc_8", "BC 8" },
    { "switch_cs_1", "CS 1" },
    { "switch_cs_2", "CS 2" },
    { "switch_cs_3", "CS 3" },
    { "switch_cs_4", "CS 4" },
    { "switch_cs_5", "CS 5" },
    { "switch_cs_6", "CS 6" },
    { "switch_cs_7", "CS 7" },
    { "switch_cs_8", "CS 8" },
    { "switch_fav_1", "Fav 1" },
    { "switch_fav_2", "Fav 2" },
    { "switch_fav_3", "Fav 3" },
    { "switch_fav_4", "Fav 4" },
    { "switch_fav_5", "Fav 5" },
    { "switch_fav_6", "Fav 6" },
    { "switch_fav_7", "Fav 7" },
    { "switch_fav_8", "Fav 8" },
    { "tcp_follows_selection_toggle", "TCP Follow" },
    { "bank_follows_selection_toggle", "Bank Follow" },
    { "focus_set_add", "Focus Add" },
    { "focus_set_clear", "Focus Clear" },
    

    { "focus_set_toggle_uf1_channel", "Focus Chan" },
    { "focus_set_pin", "Pin Focused" },
    { "focus_set_remove", "Focus Remove" },
    { "focus_set_scroll", "Focus Scroll" },
    { "focus_set_replace", "Focus = Sel" },
    { "focus_set_toggle", "Focus Toggle" },
    { "touch_to_learn_toggle", "Touch Learn" },
    { "track_scroll", "Track Scrl" },
    { "track_polarity_toggle", "Polarity" },
    { "track_select_range", "Extend Sel" },
    { "tracks_arm_all", "Arm All Trks" },
    { "uc1_outgain_fader_toggle", "Out Gain" },
    { "uf1_above_vpot_push", "UF1 VPotPush" },
    { "uf1_bank_select", "UF1 Bank Sel" },
    { "uf1_bank_step", "UF1 Bank" },
    { "uf1_dyn_bank_page", "UF1 DynPage" },
    { "uf1_extender", "UF1 Extender" },
    { "uf1_extender_side", "UF1 Ext Side" },
    { "uf8_swap_units", "Swap UF8s" },
    { "uf1_fine_toggle", "UF1 Fine" },
    { "uf1_five_to_eight", "UF1 5-8" },
    { "uf1_flip", "UF1 Flip" },
    { "uf1_hue", "UF1 Hue" },
    { "uf1_master", "UF1 Master" },
    { "uf1_page_step", "UF1 Page" },
    { "uf1_presets", "UF1 Presets" },
    { "uf1_rme", "UF1 RME" },
    { "uf1_sends_receives_toggle", "UF1 Snd/Rcv" },
    { "uf1_strip_mode_toggle", "UF1 Strip" },
    { "uf1_strip_mode_toggle_with_gui", "UF1 Strp+GUI" },
    { "uf1_time_display_step", "UF1 Time" },
    { "uf1_view_cycle", "UF1 View" },
    { "uf1_view_daw", "UF1 DAW" },
    { "uf1_view_meter", "UF1 Meter" },
    { "uf1_view_plugin", "UF1 Plugin" },
    { "uf1_view_sends", "UF1 Sends" },
    { "uf1_vpot_reset", "UF1 V-Pot" },
    { "uf8_plugin_mode_toggle", "UF8 Plug-in" },
    { "uf8_plugin_mode_toggle_with_gui", "UF8 Plg+GUI" },
    { "zoom_center", "Zoom Fit" },
    { "zoom_down", "Zoom Down" },
    { "zoom_left", "Zoom Out" },
    { "zoom_right", "Zoom In" },
    { "zoom_up", "Zoom Up" },
};

namespace { std::unordered_map<std::string, std::string> g_builtinShortLabels; }

void setBuiltinShortLabel(const std::string& name, const std::string& label)
{
    g_builtinShortLabels[name] = label.size() > 12 ? label.substr(0, 12) : label;
}

const char* builtinShortLabel(const std::string& n)
{
    for (const auto& e : kBuiltinLabels)
        if (n == e.name) return e.label;
    if (auto it = g_builtinShortLabels.find(n); it != g_builtinShortLabels.end()) return it->second.c_str();
    return "";
}

const char* builtinDescription(const std::string& n)
{
    for (const auto& d : kBuiltinDocs)
        if (n == d.name) return d.text;
    for (const auto& d : kBuiltinDocPrefixes)
        if (n.rfind(d.name, 0) == 0) return d.text;
    return "";
}

const std::vector<const char*>& builtinCategoryOrder()
{
    static const std::vector<const char*> kCats = {
        "Favourites", "Cycle Actions", "Selection Modes", "Encoder Modes",
        "Jog Modes", "Jog Actions", "Lanes",
        "Hardware Modes", "Plug-in", "Layer", "Soft-Key Bank", "SSL",
        "Bank / Page", "Automation", "Zoom", "Sends / Receives",
        "Selection Sets", "Parameter Groups", "Tracks", "Master",
        "Brightness", "Modifiers", "FX Param", "Sticky Pot", "Hue", "DynaMount", "OBS",
        "RME", "Media", "DAW", "Extensions",
    };
    return kCats;
}

// bit0 = UF8, bit1 = UC1, bit2 = UF1. Universal builtins → all three.
//
// FALLBACK ONLY. This decides from the id's prefix plus the hand-maintained
// exception blocks below, so a device-specific builtin whose name carries no
// prefix falls through to "universal" without a word. New builtins set
// BuiltinDescriptor::deviceMask at their registration site instead; that value
// wins in builtinShownForId. Do not grow the exception list.
uint8_t builtinDeviceMask(const std::string& n)
{
    // The UF1's four HARDWARE MODES are a UF1 property you set from ANYWHERE —
    // that is the whole reason they were made bindable (2026-08-11: "these make
    // each one bindable to any button on any surface"). The uf1_ prefix below
    // would have scoped them to the UF1's own picker, where they are the one
    // place you do NOT need them: MODE + soft-key already does it there. Frank
    // went looking for "UF1 METER" on a UF8 top soft-key and found nothing.
    // (The jog modes dodged this by accident — they are named jog_mode_*.)
    if (n.rfind("uf1_view_", 0) == 0) return 0b111;
    // Same reasoning as uf1_view_* right above: the UF1's lamp screen is a place
    // you want to reach from whatever surface your hand is already on.
    if (n == "uf1_hue") return 0b111;
    // Same again: which UF1 bank is up is a place, and reaching it from a UF8
    // key is no stranger than reaching a UF1 view from one (Frank 2026-09-09).
    if (n == "uf1_bank_select") return 0b111;
    if (n.rfind("uf1_", 0) == 0) return 0b100;   // UF1-only (uf1_flip/master/uf1_encoder_*/…)
    if (n.rfind("uf8_", 0) == 0) return 0b001;   // UF8-only (uf8_plugin_mode_*)
    if (n.rfind("uc1_", 0) == 0) return 0b010;   // UC1-only (uc1_outgain_fader_toggle)
    // UF8/UC1-semantics builtins that write SHARED state the UF1 does NOT read,
    // so they are a pure no-op on the UF1 — hide them from the UF1 picker, keep
    // them on UF8 + UC1 (same "not UF1" scope as the 8-strip SSL set below). The
    // uf1_ check above already claimed the UF1 counterparts (uf1_encoder_* /
    // uf1_flip / uf1_strip_mode), so this only catches the UF8/UC1 originals:
    //   · encoder_* / encoder_mode_dispatch → g_encoderMode (UF1 = g_uf1EncoderMode)
    //   · flip                              → g_flip         (UF1 = g_uf1Flip)
    //   · ssl_strip_mode_*                  → g_pluginFaderMode (UF1 = g_uf1StripMode)
    if (n.rfind("encoder_", 0) == 0
     || n == "flip"
     || n.rfind("ssl_strip_mode_", 0) == 0) return 0b011;   // UF8 + UC1, not UF1
    // 8-strip / per-strip SSL builtins — meaningless on the single-strip UF1
    // (the blueprint's UF1 drop-list). Kept on UF8 + UC1, hidden on UF1 only.
    if (n.rfind("send_all_", 0) == 0 || n.rfind("recv_all_", 0) == 0
     || n == "ssl_softkey" || n.rfind("ssl_bank_", 0) == 0
     || n.rfind("softkey_bank_", 0) == 0 || n.rfind("master_pin_", 0) == 0)
        return 0b011;                            // UF8 + UC1, not UF1
    return 0b111;                                // universal
}

int builtinDeviceForId(ButtonId id)
{
    if (id >= ButtonId::Uf1VpotAbovePush && id <= ButtonId::Uf1Jog)   return 2;
    if (id >= ButtonId::Uc1Encoder1     && id <= ButtonId::Uc1Btn360) return 1;
    return 0;
}

// The rotating controls. dispatchEncoder hands the builtin the detent as its
// `param`, so only a builtin that READS param can do anything here; a mode
// setter fires once per detent and, because uf8SetEncoderMode_ toggles back to
// Channel Select when its target is already live, flips the mode on and off as
// you turn. That is what "Encoder Mode → FX Cycle" on Shift + the UF8 channel
// encoder did: nothing to the FX, and the encoder's own mode changed underneath
// (Frank 2026-09-16, whose UC1 had the delta-aware `fx_cycle` on the same
// gesture and worked). Push slots are NOT in this list — a mode setter is
// exactly right on a button.
bool idIsRotation(ButtonId id)
{
    return id == ButtonId::ChannelEncoder
        || id == ButtonId::Uc1Encoder1
        || id == ButtonId::Uc1Encoder2
        || id == ButtonId::Uf1ChannelEncoder;
}

bool builtinShownForId(const std::string& n, ButtonId id)
{
    // An explicit mask on the descriptor wins over the name-prefix table.
    // 0 means the registration site said nothing, so fall back. See the
    // BuiltinDescriptor::deviceMask comment for why the table alone is not
    // enough.
    uint8_t mask = 0;
    auto it = g_builtins.find(n);
    if (it != g_builtins.end()) mask = it->second.deviceMask;
    if (mask == 0) mask = builtinDeviceMask(n);
    if ((mask & (1u << builtinDeviceForId(id))) == 0) return false;
    // Encoder Modes off a rotation — see idIsRotation. The two dispatchers are
    // not mode setters: they READ the live mode and pass the detent on, which is
    // the factory binding on both plain slots, so they stay.
    if (idIsRotation(id)
        && n != "encoder_mode_dispatch" && n != "uf1_encoder_mode_dispatch") {
        const char* cat = builtinCategory(n);
        if (cat && std::strcmp(cat, "Encoder Modes") == 0) return false;
    }
    return true;
}

bool builtinStateOf(const std::string& name, int param)
{
    auto it = g_builtins.find(name);
    if (it == g_builtins.end() || !it->second.stateOf) return false;
    return it->second.stateOf(param);
}

bool builtinStateOfStep(const std::string& name, const ActionStep& step)
{
    auto it = g_builtins.find(name);
    if (it == g_builtins.end()) return false;
    if (it->second.stateOfStep) return it->second.stateOfStep(step);
    if (it->second.stateOf)     return it->second.stateOf(step.param);
    return false;
}

bool builtinHasState(const std::string& name)
{
    auto it = g_builtins.find(name);
    if (it == g_builtins.end()) return false;
    return static_cast<bool>(it->second.stateOf)
        || static_cast<bool>(it->second.stateOfStep);
}


// ---- MIDI CC layer accessors ----------------------------------------------------
namespace {
void refreshCcActiveLocked_()
{
    const int l = g_cfg.activeLayer;
    g_ccActiveLayer.store((l >= 0 && l < 3 && g_cfg.layers[l].kind == LayerKind::MidiCc) ? l : -1);
}
}

LayerKind layerKind(int layer)
{
    if (layer < 0 || layer > 2) return LayerKind::Reaper;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.layers[layer].kind;
}

void setLayerKind(int layer, LayerKind kind)
{
    if (layer < 0 || layer > 2) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    Layer& L = g_cfg.layers[layer];
    if (L.kind == kind) return;
    L.kind = kind;
    if (kind == LayerKind::MidiCc) L.ccUsed = true;
    refreshCcActiveLocked_();
    persistLocked_();
}

midicc::Layer ccLayer(int layer)
{
    if (layer < 0 || layer > 2) return midicc::factoryLayer();
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    return g_cfg.layers[layer].cc;
}

void setCcLayer(int layer, const midicc::Layer& cc)
{
    if (layer < 0 || layer > 2) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.layers[layer].cc = cc;
    g_cfg.layers[layer].ccUsed = true;
    persistLocked_();
}

bool ccLayerActive()      { return g_ccActiveLayer.load() >= 0; }
int  ccLayerActiveIndex() { return g_ccActiveLayer.load(); }

void refreshCcLayerActive()
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    refreshCcActiveLocked_();
}

std::vector<std::string> ccPresetNames()
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    std::vector<std::string> v;
    for (const auto& p : g_cfg.ccPresets) v.push_back(p.name);
    return v;
}

bool saveCcPreset(const std::string& name, int layer)
{
    if (name.empty() || layer < 0 || layer > 2) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    for (auto& p : g_cfg.ccPresets)
        if (p.name == name) { p.layer = g_cfg.layers[layer].cc; persistLocked_(); return true; }
    g_cfg.ccPresets.push_back({name, g_cfg.layers[layer].cc});
    persistLocked_();
    return true;
}

bool loadCcPreset(const std::string& name, int layer)
{
    if (layer < 0 || layer > 2) return false;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    for (const auto& p : g_cfg.ccPresets)
        if (p.name == name) {
            g_cfg.layers[layer].cc = p.layer;
            g_cfg.layers[layer].ccUsed = true;
            persistLocked_();
            return true;
        }
    return false;
}

bool deleteCcPreset(const std::string& name)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    auto& v = g_cfg.ccPresets;
    const auto it = std::find_if(v.begin(), v.end(),
                                 [&](const CcPreset& p) { return p.name == name; });
    if (it == v.end()) return false;
    v.erase(it);
    persistLocked_();
    return true;
}

void setActiveLayer(int layer)
{
    if (layer < 0 || layer > 2) return;
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (g_cfg.activeLayer == layer) return;
    g_cfg.activeLayer = layer;
    refreshCcActiveLocked_();
    // Manual switch wins over a pending mixer-auto save; otherwise
    // closing the mixer would override the user's deliberate choice.
    g_savedLayer = -1;
    ensureConfigDir_();
    writeFile_(configPath_(), serialize(g_cfg));
}

void onMixerVisibilityChanged(bool visible)
{
    std::lock_guard<std::mutex> lk(g_cfgMutex);
    if (visible) {
        // Walk Layers 2/3 (index 1, 2). Layer 1 doesn't carry the flag
        // per resolved Q5. First match wins; UI invariant (Phase C) is
        // "at most one layer flagged".
        for (int i = 1; i <= 2; ++i) {
            if (g_cfg.layers[i].autoWhenMixerVisible) {
                if (g_savedLayer < 0) g_savedLayer = g_cfg.activeLayer;
                g_cfg.activeLayer = i;
                refreshCcActiveLocked_();
                return;
            }
        }
    } else {
        if (g_savedLayer >= 0) {
            g_cfg.activeLayer = g_savedLayer;
            g_savedLayer = -1;
            refreshCcActiveLocked_();
        }
    }
}

uint64_t generation()
{
    return g_bindingsGen.load(std::memory_order_relaxed);
}

Modifier lastFiredModifier(ButtonId id)
{
    const auto idx = static_cast<size_t>(id);
    if (idx >= kLastFiredModSize) return Modifier::Plain;
    const auto v = g_lastFiredMod[idx].load(std::memory_order_relaxed);
    const uint8_t mod = v & 0x7F;  // strip long-press bit
    if (mod >= kModifierCount) return Modifier::Plain;
    return static_cast<Modifier>(mod);
}

bool lastFiredWasLongPress(ButtonId id)
{
    const auto idx = static_cast<size_t>(id);
    if (idx >= kLastFiredModSize) return false;
    return (g_lastFiredMod[idx].load(std::memory_order_relaxed) & 0x80) != 0;
}

} // namespace uf8::bindings

namespace uf8 {
namespace bindings {

// One installed host per process. Default-constructed means "answers nothing",
// which is a working state: no MIDI, no key macros, no REAPER actions, and a
// config path the caller must supply before anything is loaded.
static Host g_host;
const Host& host() { return g_host; }
void setHost(Host h) { g_host = std::move(h); }

} // namespace bindings
} // namespace uf8
