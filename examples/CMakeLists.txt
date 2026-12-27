# Build the sketches as executables: the clients use a server on this machine
foreach(name server server-local server-sd client client-subscribe collections)
  set_source_files_properties(${name}/${name}.ino PROPERTIES LANGUAGE CXX)
  add_executable(${name} ${name}/${name}.ino)
  target_compile_options(${name} PRIVATE -x c++ -Wall)
  target_compile_definitions(${name} PRIVATE REDIS_HOST="127.0.0.1" USE_FILESYSTEM)
  target_link_libraries(${name} PRIVATE arduino_emulator tinyredis)
endforeach()
