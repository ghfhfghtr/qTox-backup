cmake_minimum_required(VERSION 3.16)
project(QtoxMobileLayoutTests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets Test Xml Concurrent)
add_executable(test_mobilelogin mobilelogin_test.cpp ../../src/widget/mobile/mobileloginform.cpp ../../src/widget/mobile/mobilecontacts.cpp)
target_sources(test_mobilelogin PRIVATE ../../src/persistence/smileypack.cpp ../../src/persistence/ismileysettings.cpp)

target_include_directories(test_mobilelogin PRIVATE ../.. ../../util/include)
target_link_libraries(test_mobilelogin PRIVATE Qt6::Widgets Qt6::Test Qt6::Xml Qt6::Concurrent)

qt_add_resources(test_mobilelogin mobile_brand PREFIX "/" BASE ../.. FILES ../../img/icons/qtox.svg ../../img/icons/256x256/qtox.png)

add_executable(test_mobile_chatline chatline_hidden_test.cpp ../../src/chatlog/chatline.cpp ../../src/chatlog/chatlinecontent.cpp ../../src/chatlog/chatlinecontent.h)
target_include_directories(test_mobile_chatline PRIVATE ../.. ../../util/include)
target_link_libraries(test_mobile_chatline PRIVATE Qt6::Widgets Qt6::Test)
