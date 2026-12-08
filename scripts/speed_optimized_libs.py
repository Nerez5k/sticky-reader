"""
PlatformIO post: script: compile the reading pipeline's libraries at -O2.

The platform builds everything at -Os. An environment that lists this script
keeps -Os for the application, network, TLS and Bluetooth code, and compiles
only the libraries on the path from the SD card to the panel for speed:
storage, ZIP/inflate, XML parsing, layout, fonts, rendering, image decoding
and the display driver.

Building the whole firmware at -O2 instead grew the Sticky image by 1.09 MB
(4.77 MB to 5.86 MB of a 6.4 MB OTA slot).
"""

SPEED_LIBS = frozenset((
    # Storage
    "SdFat", "SDCardManager", "hal", "FsHelpers", "Serialization",
    # Book containers and parsing
    "ZipFile", "InflateReader", "miniz", "uzlib", "expat", "Epub", "Txt", "Xtc", "LibraryIndex",
    # Text shaping, fonts and rendering
    "Utf8", "MiniBidi", "OtShaper", "EpdFont", "FreeInkFont", "GfxRenderer", "EInkDisplay",
    # Cover and page images
    "JPEGDEC", "PNGdec", "JpegToBmpConverter", "PngToBmpConverter", "BmpToBmpConverter",
))


def optimize_for_speed(env):
    # PioArduino's SDK-only pass clears lib_deps; the later app pass resolves them.
    if env.get("ARDUINO_LIB_COMPILE_FLAG") == "Build":
        return
    selected = [builder for builder in env.GetLibBuilders()
                if builder.name in SPEED_LIBS and builder.is_dependent]
    missing = SPEED_LIBS - {builder.name for builder in selected}
    if missing:
        raise RuntimeError("Speed-optimized libraries not in this build: " + ", ".join(sorted(missing)))
    for builder in selected:
        flags = [flag for flag in builder.env.get("CCFLAGS", []) if flag != "-Os"]
        builder.env.Replace(CCFLAGS=flags + ["-O2"])
    print("Compiling %d libraries at -O2" % len(selected))


if "Import" in globals():
    Import("env")  # noqa: F821 -- supplied by SCons
    optimize_for_speed(env)  # noqa: F821
