# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file Copyright.txt or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION 3.5)

file(MAKE_DIRECTORY
  "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-src"
  "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-build"
  "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-subbuild/onnxruntime-populate-prefix"
  "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-subbuild/onnxruntime-populate-prefix/tmp"
  "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-subbuild/onnxruntime-populate-prefix/src/onnxruntime-populate-stamp"
  "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-subbuild/onnxruntime-populate-prefix/src"
  "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-subbuild/onnxruntime-populate-prefix/src/onnxruntime-populate-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-subbuild/onnxruntime-populate-prefix/src/onnxruntime-populate-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/home/xps/speackerVerification/3D-Speaker/runtime/onnxruntime/projet/build/_deps/onnxruntime-subbuild/onnxruntime-populate-prefix/src/onnxruntime-populate-stamp${cfgdir}") # cfgdir has leading slash
endif()
