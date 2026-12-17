set(KRITA_REFERENCEBOARDDOCKER_SOURCES
    referenceboard_plugin.cpp
    referenceboard_dock.cpp
)
kis_add_library(kritareferenceboarddocker MODULE ${KRITA_REFERENCEBOARDDOCKER_SOURCES})
target_link_libraries(kritareferenceboarddocker kritaui)
install(TARGETS kritareferenceboarddocker DESTINATION ${KRITA_PLUGIN_INSTALL_DIR})
