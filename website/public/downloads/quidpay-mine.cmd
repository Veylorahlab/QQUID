@echo off
rem Copyright (c) 2026 The Quidpay developers
rem Distributed under the MIT software license, see the accompanying
rem file COPYING or http://www.opensource.org/licenses/mit-license.php.
rem
rem Starts the Quidpay miner. Double-click this file, or run it with the
rem number of threads: quidpay-mine.cmd 4
title Quidpay miner
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0quidpay-mine.ps1" %*
echo.
pause
