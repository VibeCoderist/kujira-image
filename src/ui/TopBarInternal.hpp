#pragma once

// Implementation-internal menu identifiers shared across the TopBar sources
// (TopBar.cpp, TopBarEvents.cpp, TopBarRender.cpp). Not part of the public API.

namespace kujira {

enum MenuIds {
    kMenuImportFolder = 100,
    kMenuSlideshow = 101,
    kMenuSlideSpeed = 102,
    kMenuRememberLight = 103,
    kMenuDarkTheme = 104,
    kMenuLanguage = 109,
    kMenuComicMargin = 110,
    kMenuFilter = 111,
    kMenuSelectPhotos = 112,
    kMenuRegisterApp = 113,
    kMenuSaveEmail = 114,
    kMenuSetWallpaper = 115,
    kMenuComicScrollSub = 116,
    kMenuMangaRtl = 117,
    kMenuReverseScroll = 118,
    kMenuReverseZoom = 119,
    kMenuTouchMomentum = 120,
    kMenuGalleryTouchpadSpeed = 124,
    kMenuGalleryWheelSpeed = 125,
    kMenuComicTouchpadSpeed = 126,
    kMenuComicWheelSpeed = 127,
    kMenuTouchpadAccel = 128,
    kMenuFramelessTiles = 121,
    kMenuFileManager = 123,
    kMenuCheckUpdates = 122,
    kMenuCopyImage = 105,
    kMenuPrintImage = 106,
    kMenuRevealFolder = 107,
    kMenuTrashImage = 108,
    kMenuDeviceBase = 200,
};

} // namespace kujira
