# Enables the ASUS USB-AC58 (Realtek RTL8812BU, 0B05:19AA, Jaguar2 C8822B, USB) in the RTL
# radio daemon. Runs AFTER patch-radio-8821cu.py in build-radio-rtl.ps1, because it widens
# the --usb gate that script already opened.
#
# EXPERIMENTAL: written from a read of the sources only. Not compiled and not tested on
# hardware at the time of writing.
#
# - radio/CMakeLists.txt: the PCIe-only daemon forces devourer's per-chip options OFF for every
#   chip it does not build, so DEVOURER_JAGUAR2_8822B is forced ON here, right after the same
#   anchor patch-radio-8821cu.py uses. A later set(... FORCE) wins, so this stays correct
#   whether or not the option was already ON.
# - radio/winawdl_radio.cpp: the --usb gate accepts the Kestrel PID table and the RTL8821CU
#   (0bda:c820). Add 0b05:19aa. devourer's WiFiDriver::CreateRadio dispatches the chip itself
#   from the SYS_CFG2 chip-id (0x0a = C8822B), so the USB id only has to get past this gate.
#
# Idempotent; exits with an error when the anchors moved.
import pathlib
import sys

NL = chr(10)
root = pathlib.Path(sys.argv[1])

cmake = root / 'radio' / 'CMakeLists.txt'
text = cmake.read_text(encoding='utf-8')
ANCHOR = 'set(DEVOURER_KESTREL_8852C ON CACHE BOOL "" FORCE)'
LINE = 'set(DEVOURER_JAGUAR2_8822B ON CACHE BOOL "" FORCE)'
if LINE in text:
    print('radio/CMakeLists.txt: DEVOURER_JAGUAR2_8822B already enabled')
else:
    if text.count(ANCHOR) != 1:
        sys.exit('radio/CMakeLists.txt: KESTREL options moved; update patch-radio-8812bu.py')
    text = text.replace(ANCHOR, ANCHOR + NL + LINE, 1)
    cmake.write_text(text, encoding='utf-8')
    print('radio/CMakeLists.txt: enabled DEVOURER_JAGUAR2_8822B for RTL8812BU')

radio = root / 'radio' / 'winawdl_radio.cpp'
rtext = radio.read_text(encoding='utf-8')
GATE_OLD = (
    '    if (!kestrel::variant_for_usb_id(vid, pid) && !(vid == 0x0bda && pid == 0xc820)) {' + NL +
    '      logger->error("radio: --usb {} is not a supported USB vid:pid (Kestrel, or RTL8821CU 0bda:c820)",' + NL
)
GATE_NEW = (
    '    if (!kestrel::variant_for_usb_id(vid, pid) && !(vid == 0x0bda && pid == 0xc820) &&' + NL +
    '        !(vid == 0x0b05 && pid == 0x19aa)) {' + NL +
    '      logger->error("radio: --usb {} is not a supported USB vid:pid (Kestrel, RTL8821CU 0bda:c820, or RTL8812BU 0b05:19aa)",' + NL
)
if 'pid == 0x19aa' in rtext:
    print('winawdl_radio.cpp: RTL8812BU USB gate already open')
else:
    if rtext.count(GATE_OLD) != 1:
        sys.exit('winawdl_radio.cpp: --usb gate moved (did patch-radio-8821cu.py run first?); update patch-radio-8812bu.py')
    rtext = rtext.replace(GATE_OLD, GATE_NEW, 1)
    rtext = rtext.replace('--usb vid:pid drives a USB adapter (Kestrel or RTL8821CU) through',
                          '--usb vid:pid drives a USB adapter (Kestrel, RTL8821CU or RTL8812BU) through', 1)
    radio.write_text(rtext, encoding='utf-8')
    print('winawdl_radio.cpp: --usb accepts RTL8812BU (0b05:19aa)')
