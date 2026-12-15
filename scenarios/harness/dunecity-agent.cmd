@echo off
rem dunecity-agent: LLM players for Dune City. Runs dunecity-agent.py beside this file with the
rem Python the game ships in python\ beside it, or with %DUNECITY_PYTHON% when set.
setlocal
set "python=%DUNECITY_PYTHON%"
if not defined python set "python=%~dp0python\python.exe"
"%python%" -B -u -X utf8 "%~dp0dunecity-agent.py" %*
