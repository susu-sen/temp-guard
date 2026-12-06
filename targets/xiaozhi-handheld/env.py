# This file is injected late into rg_tool.py, you can run arbitrary python code here
# Espressif chip in the device
IDF_TARGET = "esp32s3"
# .fw file format (none = generate .img for esptool direct flashing)
FW_FORMAT = "none"
# Build only what we need: launcher + retro-core (NES/PCE/G&W/Lynx/SMS/GG)
DEFAULT_APPS = "launcher retro-core"
