# Runs before project(): turns the most common Windows setup mistakes into a clear message
# instead of CMake's generic "could not find any instance of Visual Studio" error.
if(NOT CMAKE_HOST_WIN32)
    return()
endif()

set(_vox_fix_hint
    "Abhilfe:\n"
    "  1. Build-Ordner loeschen: ${CMAKE_BINARY_DIR}\n"
    "  2. CMake ${CMAKE_VERSION} pruefen: fuer Visual Studio 2026 ist CMake >= 4.2 noetig\n"
    "     (winget install Kitware.CMake, danach neues Terminal oeffnen).\n"
    "  3. Oder ohne Visual-Studio-Generator bauen, in der\n"
    "     \"x64 Native Tools-Eingabeaufforderung fuer VS 2026\":\n"
    "       cmake --preset windows-ninja\n"
    "       cmake --build --preset windows-ninja\n")

# The windows-release preset asks for -A x64. If CMake knows no installed Visual Studio it falls
# back to "NMake Makefiles", which then fails with an unrelated platform error.
if(CMAKE_GENERATOR_PLATFORM AND NOT CMAKE_GENERATOR MATCHES "^Visual Studio")
    string(JOIN "" _vox_msg
        "CMake ${CMAKE_VERSION} hat kein passendes Visual Studio gefunden und waehlt "
        "stattdessen den Generator \"${CMAKE_GENERATOR}\".\n"
        "Wahrscheinlich ist dieses CMake aelter als 4.2 und kennt Visual Studio 2026 noch nicht.\n"
        ${_vox_fix_hint})
    message(FATAL_ERROR "${_vox_msg}")
endif()

# A build folder configured earlier for Visual Studio 2017/2019/2022 that is no longer installed.
if(CMAKE_GENERATOR MATCHES "^Visual Studio (15|16|17) " AND NOT CMAKE_GENERATOR_INSTANCE)
    cmake_host_system_information(RESULT _vox_vs_dir QUERY VS_${CMAKE_MATCH_1}_DIR)
    if(NOT _vox_vs_dir)
        string(JOIN "" _vox_msg
            "Generator \"${CMAKE_GENERATOR}\" ist eingestellt, diese Visual-Studio-Version ist aber "
            "nicht installiert.\n"
            "Meist stammt die Einstellung aus einem alten Build-Ordner (CMakeCache.txt) oder aus der "
            "Umgebungsvariable CMAKE_GENERATOR.\n"
            ${_vox_fix_hint})
        message(FATAL_ERROR "${_vox_msg}")
    endif()
endif()
