cmake_minimum_required(VERSION 3.10)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
endif()
project(vwbench C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
set(VITA_APP_NAME "VW I/O Bench")
set(VITA_TITLEID  "VWBENCH01")
set(VITA_VERSION  "01.00")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall")
add_executable(vwbench main.c)
target_link_libraries(vwbench z SceLibKernel_stub SceIofilemgr_stub ScePower_stub SceKernelThreadMgr_stub SceAppMgr_stub taihen_stub SceNet_stub SceSysmodule_stub SceKernelModulemgr_stub)
vita_create_self(eboot.bin vwbench UNSAFE)
vita_create_vpk(vwbench.vpk ${VITA_TITLEID} eboot.bin VERSION ${VITA_VERSION} NAME ${VITA_APP_NAME}
  FILE ${VWTRACE_SKPRX} vwtrace.skprx
  FILE ${VWDUMP_SKPRX} vwdump.skprx
  FILE ${VWMKDIR_SKPRX} vwmkdir.skprx
  FILE ${VWRCACHE_SKPRX} vwrcache.skprx)
