# Installation and packages: Linux .deb (CPack), macOS app bundle, Windows folder (+ Inno Setup in CI).
include(GNUInstallDirs)

if(LIBREIR_GUI)
  set_target_properties(libreir-gui PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.ohlincha.libreir
    MACOSX_BUNDLE_BUNDLE_NAME LibreIR
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_ICON_FILE LibreIR.icns
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in)   # adds the camera permission text
  if(APPLE)
    configure_file(resources/icon.icns ${CMAKE_CURRENT_BINARY_DIR}/LibreIR.icns COPYONLY)
    target_sources(libreir-gui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/LibreIR.icns)
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/LibreIR.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  elseif(WIN32)
    set(ICON_FILE ${CMAKE_CURRENT_SOURCE_DIR}/resources/icon.ico)
    configure_file(packaging/windows/libreir.rc ${CMAKE_CURRENT_BINARY_DIR}/libreir.rc @ONLY)
    target_sources(libreir-gui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/libreir.rc)
  endif()
endif()

if(WIN32)
  install(TARGETS libreir-cli RUNTIME DESTINATION .)
  if(LIBREIR_GUI)
    install(TARGETS libreir-gui RUNTIME DESTINATION .)
  endif()
  install(FILES LICENSE DESTINATION . RENAME LICENSE.txt)
  install(FILES AGENTS.md README.md DESTINATION .)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
  set(CMAKE_INSTALL_UCRT_LIBRARIES OFF)
  include(InstallRequiredSystemLibraries)
elseif(APPLE)
  if(LIBREIR_GUI)
    install(TARGETS libreir-gui BUNDLE DESTINATION .)
    install(TARGETS libreir-cli RUNTIME DESTINATION LibreIR.app/Contents/MacOS)
  else()
    install(TARGETS libreir-cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  endif()
else()
  install(TARGETS libreir-cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  if(LIBREIR_GUI)
    install(TARGETS libreir-gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/linux/io.github.ohlincha.libreir.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES resources/icon.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
            RENAME io.github.ohlincha.libreir.png)
    install(FILES resources/icon.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
            RENAME io.github.ohlincha.libreir.svg)
  endif()

  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/libreir RENAME copyright)
  install(FILES AGENTS.md README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/libreir)

  set(CPACK_GENERATOR DEB)
  set(CPACK_PACKAGE_NAME libreir)
  set(CPACK_PACKAGE_VENDOR "LibreIR contributors")
  set(CPACK_PACKAGE_CONTACT "LibreIR contributors <https://github.com/ohlincha/libreir/issues>")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Open software for FTIR spectrometers")
  set(CPACK_PACKAGE_DESCRIPTION "Drives Harry over its Ethernet link: background and sample scans,\n"
      " absorbance or %T computed from the interferograms on the PC, vacuum control; saves CSV, JCAMP-DX and the\n"
      " raw spectrometer file, and reads spectrometer files. A JSON command line and a local socket let an AI agent drive the session.")
  string(REPLACE ";" "" CPACK_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
  set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/ohlincha/libreir")
  set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
  set(CPACK_STRIP_FILES ON)
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set(CPACK_DEBIAN_PACKAGE_SECTION science)
  set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${CPACK_PACKAGE_CONTACT}")
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland")
  include(CPack)
endif()
