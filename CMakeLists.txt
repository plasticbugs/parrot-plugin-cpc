# Amstrad CPC: Plays Amstrad CPC 464 and 6128 games from disk images.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/CPC.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# Made by tools/new-plugin.py.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(amstrad_cpc C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built (your
# Mac today, GitHub's release build tomorrow): __DATE__ and __TIME__ come from
# SOURCE_DATE_EPOCH, fixed here (2026-12-30).
set(BUILD_EPOCH 1798588800)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

set(FW ${CMAKE_CURRENT_LIST_DIR}/sdk/firmware/revc)
add_executable(amstrad_cpc src/main.c src/pages.c src/store.c src/sna.c src/typist.c
               src/cpc.c src/cpcz80.c src/cpcvid.c src/cpcsnd.c src/fdc.c src/dsk.c
               lib/ay8910/ay8910.c lib/ay2sn/ay2sn.c lib/nescv/nescv.c
               lib/arcade/arclist.c lib/arcade/arcdac.c ${FW}/sdk/swzip.c)
target_include_directories(amstrad_cpc PRIVATE src lib lib/ay8910)
# the picture's encoder: lists with samples, keys compared a word at a time,
# and a smaller memory of rows (76K in all, not 92K)
target_compile_definitions(amstrad_cpc PRIVATE NESCV_PCM NESCV_FAST_KEYS NESCV_MEMO_BITS=11)
target_compile_options(amstrad_cpc PRIVATE -Wall -Wextra)
# RAM is short (the CPC has 128K of its own): the files that needn't be fast are built small
set_source_files_properties(src/main.c src/pages.c src/store.c src/sna.c src/typist.c src/fdc.c src/dsk.c src/cpcsnd.c
    lib/ay2sn/ay2sn.c ${FW}/sdk/swzip.c ${FW}/sdplayer/fsro.c PROPERTIES COMPILE_OPTIONS "-Os")
set_source_files_properties(src/cpcz80.c src/cpc.c lib/ay8910/ay8910.c PROPERTIES COMPILE_OPTIONS "-O2")
parrotcart_frames(amstrad_cpc CONTROLLER2 BACK_TO_BACK)     # the frame kernel, for lists back to back (the samples),
                                  # reading the console's controller 2 too (cvf_input2)

# The features (docs/features.md). Each one links its code, sets up the
# USB port with only what it needs, and puts its flag in the .CVP's USES:
#   PADS KEYBOARD MOUSE MIDI_IN   the USB port as a host, through a powered hub
#   MIDI_OUT                      the USB port as a MIDI device, on a computer
#   MIDI_TIMED                    with MIDI_IN or MIDI_OUT: MIDI sent on time
#   PSRAM                         the 8 MB PSRAM
#   CARD                          the card: files and saves (a plugin with
#                                 OPENS needs it to read its file)
# To add one later, add its word here and its code to src/main.c.
cvcart_features(amstrad_cpc PADS KEYBOARD PSRAM CARD)

# The plugin (docs/plugin-rules.md): the ID is yours for good; the version
# is the release's tag without its v.
cvcart_plugin(amstrad_cpc ID parrotcart.cpc NAME "Amstrad CPC" VERSION 0.1.1 BY "Parrot Cart"
              ICON src/icon.txt README CART-README.md FILE CPC.CVP
              HOME "/Amstrad CPC" OPENS .dsk .sna .zip FILE_ICON src/file_icon.txt)
