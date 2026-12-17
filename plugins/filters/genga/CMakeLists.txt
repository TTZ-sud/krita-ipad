set(kritagengafilter_SOURCES
    genga_filter.cpp
)

kis_add_library(kritagengafilter MODULE ${kritagengafilter_SOURCES})
target_link_libraries(kritagengafilter kritaui)
install(TARGETS kritagengafilter DESTINATION ${KRITA_PLUGIN_INSTALL_DIR})
