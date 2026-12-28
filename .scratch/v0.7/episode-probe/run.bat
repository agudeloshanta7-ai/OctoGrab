@echo off
setlocal
cd /d "%~dp0..\..\.." || exit /b 1
if not exist build\msvc-ninja\CMakeCache.txt (
    cmake --preset msvc-ninja || exit /b 1
)
cmake -S .scratch/v0.7/episode-probe -B build/v07-episodes -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo || exit /b 1
cmake --build build/v07-episodes --target episode_probe --parallel 8 || exit /b 1
python -X utf8 -B .scratch\v0.7\episode-probe\check.py %*
exit /b %errorlevel%
