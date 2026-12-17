# Host regression hashes. Regenerate with `make print-goldens` after an intended DSP change.
G_GRAIN := 0xaaa4ce4d
G_FILTER := 0x731ec9d1
G_DELAY := 0x35a47e11
G_REVERB := 0x9e072f46
G_MOD_0 := 0x1d03485e
G_MOD_1 := 0x346bb64c
G_MOD_2 := 0x5dca8822
G_MOD_3 := 0x3b8665f2
G_MOD_4 := 0xce89f4b1
G_MOD_5 := 0xc19aed2d
G_MOD_6 := 0x88bf24b0
G_CHAIN := 0x7f834739
G_MOVERS := 0x783b63c0
GOLDENS := $(foreach g,GRAIN FILTER DELAY REVERB MOD_0 MOD_1 MOD_2 MOD_3 MOD_4 MOD_5 MOD_6 CHAIN MOVERS,-DGOLDEN_$(g)=$(G_$(g)))
