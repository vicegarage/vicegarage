cmake_minimum_required(VERSION 3.21)
project(ViceGarage CXX C)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "ViceGarage is x64 only (configure with -A x64)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
# Static CRT: the game folder can hold its own vcruntime140.dll / msvcp140.dll,
# which a /MD build would pick up instead of the system ones.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# A VISE plugin: VISE (https://github.com/letilav0/VISE) loads the .asi from its plugins folder and hands it a table of
# calls, which external/vise/include/vise.h describes. Nothing of VISE is linked in.
add_library(ViceGarage SHARED
  src/main.cpp src/entry.cpp src/host.cpp
  src/property.cpp src/property_rules.cpp src/listing.cpp src/names.cpp src/icons.cpp src/realty.cpp src/pictures.cpp src/pictures.rc src/paint.cpp src/settings.cpp src/lot_rules.cpp
  src/menu.cpp src/family.cpp src/words.cpp src/words_table.cpp src/app.rc
   src/favourites_rules.cpp src/favourites.cpp
  src/cars.cpp src/car_pages.cpp src/car_file.cpp src/garage_rules.cpp src/garages.cpp src/looks.cpp
  src/owned.cpp src/records.cpp src/deal.cpp
  src/impound.cpp src/lost_cars.cpp src/lost_rules.cpp src/place.cpp src/reserved.cpp
  src/bays.cpp)
target_include_directories(ViceGarage PRIVATE
  src
  external/vise/include)
set_target_properties(ViceGarage PROPERTIES SUFFIX ".asi")
target_compile_options(ViceGarage PRIVATE /W4 /utf-8 /bigobj)

# cmake --install build --config Release --prefix dist
install(TARGETS ViceGarage RUNTIME DESTINATION .)
