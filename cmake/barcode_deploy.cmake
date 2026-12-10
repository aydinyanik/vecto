if(TARGET Vecto)
  set(_barcode_copy "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:zint>" "$<TARGET_FILE_DIR:Vecto>")
  add_custom_command(TARGET Vecto POST_BUILD COMMAND ${_barcode_copy} VERBATIM)
  add_custom_target(vecto-deploy-barcode ALL
    COMMAND ${_barcode_copy}
    DEPENDS Vecto zint
    COMMENT "Checking the runtime-loaded Barcode library"
    VERBATIM)
  include(GNUInstallDirs)
  # Runtime dependency scanners cannot discover an explicitly loaded library.
  install(FILES "$<TARGET_FILE:zint>" DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
