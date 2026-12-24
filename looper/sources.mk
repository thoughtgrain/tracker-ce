# What the looper is made of, shared by the device build (makefile) and the simulator build
# (host/makefile). Paths are relative to looper/ and to core/.
LOOPER_SOURCES := source/engine/Engine.cpp source/engine/Fx.cpp source/engine/Clouds.cpp source/engine/Pager.cpp \
  source/ui/Gfx.cpp source/ui/Ui.cpp source/ui/Pages.cpp source/ui/StepPages.cpp source/ui/SystemPages.cpp source/ui/EditPage.cpp source/ui/TemplatePage.cpp source/ui/ImportPage.cpp source/ui/MachineSettings.cpp source/import/TrackerRender.cpp source/ui/NamePage.cpp source/ui/SongPage.cpp source/ui/Recorder.cpp source/ui/UserPresets.cpp \
  source/ui/LoadLog.cpp source/ui/SampleFile.cpp source/ui/BrowserPage.cpp source/ui/Project.cpp source/ui/CardReels.cpp source/ui/MidiLink.cpp source/ui/App.cpp source/app/LooperMain.cpp

# The few files of the tracker firmware the looper uses as they are: the fonts, their
# decompressor, the card-path helpers the platform code calls, the perform engine's modules
# (the looper's shared modulation effect is its Mod module) and the file manager's WAV
# decoder, which is what the sample browser loads with.
LOOPER_CORE_SOURCES := libs/NewDisplay/CompressionRLE.cpp \
  libs/fonts/RobotoMono-Bold_17_L4.cpp libs/fonts/RobotoMono-Light_14_L4.cpp \
  libs/fonts/RobotoMono-Light_17_L4.cpp libs/fonts/RobotoMono-Regular_12_L4.cpp \
  libs/fonts/RobotoMono-Regular_14_L4.cpp \
  source/SdPaths.cpp source/SdTextFile.cpp source/util_string.cpp \
  AudioEngine/performEngine/PerformModules.cpp FileManager/AudioDataUtilities.cpp
