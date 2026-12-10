file(GLOB_RECURSE _headers
  "${ROOT}/*.hpp" "${ROOT}/*.h" "${ROOT}/*.inc"
  "${APPLICATION_ROOT}/*.hpp" "${APPLICATION_ROOT}/*.h" "${APPLICATION_ROOT}/*.inc"
)
if(NOT _headers)
  message(FATAL_ERROR "No public core headers found under ${ROOT}")
endif()
foreach(_header IN LISTS _headers)
  file(READ "${_header}" _content)
  if(_content MATCHES "#include[ \t]*[<\"](OpenColorIO|OpenImageIO)/" OR
     _content MATCHES "(OCIO_NAMESPACE|OIIO_NAMESPACE|OCIO::|OIIO::)" OR
     _content MATCHES "#include[ \t]*[<\"]box2d/" OR
     _content MATCHES "b2(World|Body|Shape|Joint)Id" OR
     _content MATCHES "#include[ \t]*[<\"]Q[A-Za-z]" OR
     _content MATCHES "#include[ \t]*[<\"]include/(core|gpu)/Sk" OR
     _content MATCHES "#include[ \t]*[<\"](windows|d3d|dxgi|dcomp|wrl)" OR
     _content MATCHES "(^|[^A-Za-z0-9_])(QObject|QString|QWidget|SkCanvas|SkSurface|sk_sp|HWND|HRESULT|IUnknown|IDXGI[A-Za-z0-9_]*|ID3D12[A-Za-z0-9_]*|IDComposition[A-Za-z0-9_]*)([^A-Za-z0-9_]|$)")
    message(FATAL_ERROR "Framework/platform type leaked into public core/application header: ${_header}")
  endif()
endforeach()
message(STATUS "Public core/application headers are free of Qt, Skia, OCIO, OIIO, COM, and Windows GPU types")
