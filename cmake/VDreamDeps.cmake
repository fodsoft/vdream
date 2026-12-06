# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# ---------------------------------------------------------------------------
# Optional libraries of the core:
#   libarchive  reads .zip .7z .rar .tar .gz .bz2 .xz .zst ... (core/media.c)
#   libchdr     reads MAME .chd disc images (core/vflash/cdrom.c)
#
# Each one is taken from the system when it is installed (apt, brew, vcpkg,
# MSYS2) and downloaded and built from source otherwise, exactly like SDL3.
# If neither works the core still builds, without that feature.
# ---------------------------------------------------------------------------
include(FetchContent)

# CMake 4 refuses projects that still ask for a minimum below 3.5 (libarchive 3.7 does). This lets the
# downloaded sources configure without editing them.
if (NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
	set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()

option(VDREAM_ARCHIVE_SUPPORT "Read games from zip/7z/rar/tar... archives (libarchive)" ON)
option(VDREAM_CHD_SUPPORT     "Read MAME CHD disc images (libchdr)" ON)

set(VDREAM_DEP_LIBS "")
set(VDREAM_DEP_DEFS "")

# --- zlib + liblzma, needed by libarchive for .zip/.gz and .7z/.xz ----------
macro(vdream_fetch_compression_libs)
	find_package(ZLIB QUIET)
	if (NOT ZLIB_FOUND)
		set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
		set(ZLIB_BUILD_SHARED   OFF CACHE BOOL "" FORCE)
		set(ZLIB_BUILD_STATIC   ON  CACHE BOOL "" FORCE)
		set(ZLIB_INSTALL        OFF CACHE BOOL "" FORCE)
		FetchContent_Declare(vd_zlib
			GIT_REPOSITORY https://github.com/madler/zlib.git
			GIT_TAG        v1.3.1
			GIT_SHALLOW    ON)
		FetchContent_MakeAvailable(vd_zlib)
		set(ZLIB_INCLUDE_DIR "${vd_zlib_SOURCE_DIR};${vd_zlib_BINARY_DIR}" CACHE STRING "" FORCE)
		set(ZLIB_LIBRARY zlibstatic CACHE STRING "" FORCE)
		set(ZLIB_LIBRARY_RELEASE zlibstatic CACHE STRING "" FORCE)
	endif()
	find_package(LibLZMA QUIET)
	if (NOT LIBLZMA_FOUND)
		# xz registers 13 tests of its own with ctest, whose programs are not built here
		set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
		set(XZ_TOOL_XZ OFF CACHE BOOL "" FORCE)
		set(XZ_TOOL_XZDEC OFF CACHE BOOL "" FORCE)
		set(XZ_TOOL_LZMADEC OFF CACHE BOOL "" FORCE)
		set(XZ_TOOL_LZMAINFO OFF CACHE BOOL "" FORCE)
		set(XZ_TOOL_SYMLINKS OFF CACHE BOOL "" FORCE)
		set(XZ_TOOL_SCRIPTS OFF CACHE BOOL "" FORCE)
		set(XZ_NLS OFF CACHE BOOL "" FORCE)
		set(XZ_DOXYGEN OFF CACHE BOOL "" FORCE)
		FetchContent_Declare(vd_xz
			GIT_REPOSITORY https://github.com/tukaani-project/xz.git
			GIT_TAG        v5.8.1
			GIT_SHALLOW    ON)
		FetchContent_MakeAvailable(vd_xz)
		set(LIBLZMA_INCLUDE_DIR "${vd_xz_SOURCE_DIR}/src/liblzma/api" CACHE PATH "" FORCE)
		set(LIBLZMA_LIBRARY liblzma CACHE STRING "" FORCE)
		set(LIBLZMA_LIBRARY_RELEASE liblzma CACHE STRING "" FORCE)
	endif()
endmacro()

if (VDREAM_ARCHIVE_SUPPORT)
	find_package(LibArchive QUIET)
	if (LibArchive_FOUND)
		list(APPEND VDREAM_DEP_LIBS LibArchive::LibArchive)
		list(APPEND VDREAM_DEP_DEFS VDREAM_HAVE_ARCHIVE)
		message(STATUS "libarchive: system (${LibArchive_VERSION})")
	elseif (VDREAM_FETCH_DEPS)
		vdream_fetch_compression_libs()
		foreach (o ENABLE_TEST ENABLE_INSTALL ENABLE_TAR ENABLE_CPIO ENABLE_CAT ENABLE_UNZIP ENABLE_OPENSSL
				ENABLE_LIBB2 ENABLE_LZ4 ENABLE_ZSTD ENABLE_ICONV ENABLE_LIBXML2 ENABLE_EXPAT ENABLE_PCREPOSIX
				ENABLE_PCRE2POSIX ENABLE_ACL ENABLE_XATTR ENABLE_CNG ENABLE_MBEDTLS ENABLE_NETTLE
				ENABLE_LZO ENABLE_BZip2 ENABLE_WERROR)
			set(${o} OFF CACHE BOOL "" FORCE)
		endforeach()
		# No system regex needed (and none on MSVC): libarchive falls back to its own matcher.
		set(POSIX_REGEX_LIB NONE CACHE STRING "" FORCE)
		set(ENABLE_ZLIB ON CACHE BOOL "" FORCE)
		set(ENABLE_LZMA ON CACHE BOOL "" FORCE)
		FetchContent_Declare(libarchive
			GIT_REPOSITORY https://github.com/libarchive/libarchive.git
			GIT_TAG        v3.7.7
			GIT_SHALLOW    ON)
		if (MSVC)
			# Its probe for these three fails on MSVC, where they are compiler intrinsics, and it then
			# defines replacements of its own that the compiler refuses (error C2169). They always exist.
			foreach (f WCSCPY WCSLEN WCSCMP)
				set(HAVE_${f} 1 CACHE INTERNAL "")
			endforeach()
		endif()
		FetchContent_MakeAvailable(libarchive)
		# Only the static library is linked; do not build (and ship) the shared one too.
		if (TARGET archive)
			set_target_properties(archive PROPERTIES EXCLUDE_FROM_ALL ON)
		endif()
		list(APPEND VDREAM_DEP_LIBS archive_static)
		list(APPEND VDREAM_DEP_DEFS VDREAM_HAVE_ARCHIVE LIBARCHIVE_STATIC)
		set(VDREAM_ARCHIVE_INCLUDE "${libarchive_SOURCE_DIR}/libarchive")
		message(STATUS "libarchive: built from source")
	else()
		message(WARNING "libarchive not found: archives (.zip, .7z...) will not open. Install it or enable VDREAM_FETCH_DEPS.")
	endif()
endif()

# --- libchdr ----------------------------------------------------------------
if (VDREAM_CHD_SUPPORT)
	find_library(VD_CHDR_LIB NAMES chdr chdr-static)
	find_path(VD_CHDR_INC libchdr/chd.h)
	if (VD_CHDR_LIB AND VD_CHDR_INC)
		list(APPEND VDREAM_DEP_LIBS ${VD_CHDR_LIB})
		list(APPEND VDREAM_DEP_DEFS VDREAM_HAVE_CHD)
		set(VDREAM_CHD_INCLUDE ${VD_CHDR_INC})
		message(STATUS "libchdr: system")
	elseif (VDREAM_FETCH_DEPS)
		set(WITH_SYSTEM_ZLIB OFF CACHE BOOL "" FORCE)
		set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
		set(BUILD_SHARED_LIBS_SAVED ${BUILD_SHARED_LIBS})
		set(BUILD_SHARED_LIBS OFF)
		FetchContent_Declare(libchdr
			GIT_REPOSITORY https://github.com/rtissera/libchdr.git
			GIT_TAG        607694ca0812edfc9cc2030c64634fc2393668de)
		FetchContent_MakeAvailable(libchdr)
		set(BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS_SAVED})
		list(APPEND VDREAM_DEP_LIBS chdr-static)
		list(APPEND VDREAM_DEP_DEFS VDREAM_HAVE_CHD)
		set(VDREAM_CHD_INCLUDE "${libchdr_SOURCE_DIR}/include")
		message(STATUS "libchdr: built from source")
	else()
		message(WARNING "libchdr not found: .chd discs will not open. Install it or enable VDREAM_FETCH_DEPS.")
	endif()
endif()
