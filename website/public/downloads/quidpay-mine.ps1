# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Quidpay CPU miner helper for Windows.
#
# Mines with the node's built-in yespower miner. Each thread uses its own
# address from your wallet, so the threads never repeat each other's work.
# Every round tries a limited number of hashes and then asks the node for a
# fresh block template, so a thread never keeps working on an old block.
#
# The script starts the node (quidpayd.exe) if it is not running yet, loads the
# wallet or creates it the first time, waits until the node has caught up with
# the network and then mines. Rewards go to addresses from your own wallet; the
# script contains no address.
#
# Easiest: double-click quidpay-mine.cmd in the same folder.
# Usage:   powershell -ExecutionPolicy Bypass -File quidpay-mine.ps1 [threads] [wallet-name]
# Stop:    press Ctrl+C, or close the window
#
# Set the environment variable QPAY_BIN to the folder that holds quidpayd.exe
# and quidpay-cli.exe if they are not next to this script or in its bin folder.
param(
    [int]$Threads = 0,
    [string]$Wallet = 'main'
)

$ErrorActionPreference = 'Continue'
$tries = 20000
if ($env:QPAY_TRIES_PER_ROUND) { $tries = [int]$env:QPAY_TRIES_PER_ROUND }

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = ''
if ($env:OS -eq 'Windows_NT') { $exe = '.exe' }

function Find-Program([string]$name) {
    $folders = @()
    if ($env:QPAY_BIN) { $folders += $env:QPAY_BIN }
    $folders += $here
    $folders += (Join-Path $here 'bin')
    foreach ($folder in $folders) {
        $path = Join-Path $folder ($name + $exe)
        if (Test-Path -LiteralPath $path) { return $path }
    }
    $found = Get-Command ($name + $exe) -ErrorAction SilentlyContinue
    if ($found) { return $found.Source }
    return $null
}

function Stop-WithMessage([string]$message) {
    Write-Host $message -ForegroundColor Red
    exit 1
}

function Get-Time { return (Get-Date -Format 'HH:mm:ss') }

$cli = Find-Program 'quidpay-cli'
if (-not $cli) {
    Stop-WithMessage "Cannot find quidpay-cli$exe. Keep this script in the unpacked Quidpay folder, next to the bin folder."
}

# Run quidpay-cli and return its exit code and everything it printed.
function Invoke-Cli {
    $text = (& $cli @args 2>&1 | Out-String)
    return New-Object PSObject -Property @{ Code = $LASTEXITCODE; Text = $text.Trim() }
}

function Get-ChainInfo {
    $result = Invoke-Cli getblockchaininfo
    if ($result.Code -ne 0) { return $null }
    try { return ($result.Text | ConvertFrom-Json) } catch { return $null }
}

$cores = [Environment]::ProcessorCount
if ($Threads -lt 1) { $Threads = [Math]::Max(1, $cores - 1) }

# Start the node if it is not running.
$startedNode = $false
if (-not (Get-ChainInfo)) {
    $daemon = Find-Program 'quidpayd'
    if (-not $daemon) {
        Stop-WithMessage "The node is not running and quidpayd$exe was not found. Keep this script in the unpacked Quidpay folder."
    }
    Write-Host "Starting the Quidpay node. It keeps running in its own window; do not close that window while you mine."
    $rpcThreads = [Math]::Max(16, $Threads + 8)
    if ($exe) {
        Start-Process -FilePath $daemon -ArgumentList "-rpcthreads=$rpcThreads" -WindowStyle Minimized
    } else {
        Start-Process -FilePath $daemon -ArgumentList "-rpcthreads=$rpcThreads"
    }
    $startedNode = $true
    $waited = 0
    while (-not (Get-ChainInfo)) {
        Start-Sleep -Seconds 3
        $waited += 3
        if ($waited -ge 180) {
            Stop-WithMessage "The node did not start. If the Quidpay wallet program is open, close it and try again."
        }
    }
}
if (-not $startedNode -and $Threads -gt 12) {
    Write-Host "Note: the node was already running. If you see 'work queue depth exceeded', stop the node with 'quidpay-cli stop' and start this script again, so it can start the node with room for $Threads threads."
}

# The node is ready when it has caught up with the network. A brand-new chain
# has no recent block, so every node reports that it is still syncing until the
# first blocks exist. In that case the node is ready when it has peers and
# nobody has shown it a block yet.
function Test-CaughtUp {
    $info = Get-ChainInfo
    return ($info -and ($info.initialblockdownload -eq $false))
}
function Test-NodeReady {
    $info = Get-ChainInfo
    if (-not $info) { return $false }
    if ($info.initialblockdownload -eq $false) { return $true }
    $peers = 0
    $count = Invoke-Cli getconnectioncount
    if ($count.Code -eq 0) { $peers = [int]$count.Text }
    return (($info.blocks -eq 0) -and ($info.headers -eq 0) -and ($peers -gt 0))
}

if ($env:QPAY_SKIP_SYNC_CHECK -ne '1') {
    $told = $false
    while ($true) {
        # Two checks half a minute apart, so a node that has only just started
        # gets time to hear about existing blocks from its peers.
        if (Test-NodeReady) {
            if (Test-CaughtUp) { break }
            Start-Sleep -Seconds 30
            if (Test-NodeReady) { break }
        }
        if (-not $told) {
            Write-Host "Your node is still syncing or has no connections yet. Mining starts by itself when it has caught up."
            $told = $true
        }
        Start-Sleep -Seconds 10
    }
}

# Load the wallet, or create it the first time.
$wallets = Invoke-Cli listwallets
if ($wallets.Text -notmatch ('"' + [regex]::Escape($Wallet) + '"')) {
    $load = Invoke-Cli loadwallet $Wallet
    if ($load.Code -ne 0) {
        $create = Invoke-Cli createwallet $Wallet
        if ($create.Code -ne 0) { Stop-WithMessage ("Could not create the wallet: " + $create.Text) }
        Write-Host "Created a new wallet called '$Wallet'. Protect it with a password and back it up (see the mining guide)." -ForegroundColor Yellow
    }
}

# One address per thread. A thread keeps its address between runs.
function Get-ThreadAddress([int]$number) {
    $label = "miner-thread-$number"
    $existing = Invoke-Cli "-rpcwallet=$Wallet" getaddressesbylabel $label
    if ($existing.Code -eq 0 -and $existing.Text -match '"([A-Za-z0-9]{20,})"\s*:\s*\{') { return $Matches[1] }
    $new = Invoke-Cli "-rpcwallet=$Wallet" getnewaddress $label
    if ($new.Code -ne 0) { Stop-WithMessage ("Could not get an address from the wallet: " + $new.Text) }
    return $new.Text
}

$worker = {
    param($cli, $address, $tries, $number)
    while ($true) {
        $out = (& $cli generatetoaddress 1 $address $tries 2>&1 | Out-String)
        $time = Get-Date -Format 'HH:mm:ss'
        if ($out -match '[0-9a-f]{64}') {
            "$time thread $number found block $($Matches[0])"
        } elseif ($out -match 'time-before-launch') {
            if ($number -eq 1) { "$time The network has not launched yet. Mining starts by itself at the launch time." }
            Start-Sleep -Seconds 30
        } elseif ($out -match 'error') {
            "$time thread ${number}: $($out.Trim())"
            Start-Sleep -Seconds 5
        }
    }
}

Write-Host "Mining with $Threads of $cores threads into wallet '$Wallet'. Press Ctrl+C to stop."
$jobs = @()
try {
    for ($i = 1; $i -le $Threads; $i++) {
        $address = Get-ThreadAddress $i
        $jobs += Start-Job -ScriptBlock $worker -ArgumentList $cli, $address, $tries, $i
    }
    $lastNote = Get-Date
    while ($true) {
        foreach ($line in (Receive-Job -Job $jobs)) { Write-Host $line }
        Start-Sleep -Seconds 2
        # A sign of life every ten minutes.
        if (((Get-Date) - $lastNote).TotalMinutes -ge 10) {
            $lastNote = Get-Date
            $info = Get-ChainInfo
            if ($info) {
                Write-Host "$(Get-Time) still mining, network height $($info.blocks)"
            } else {
                Write-Host "$(Get-Time) the node does not answer. If it was closed, start this script again."
            }
        }
    }
} finally {
    Write-Host ""
    Write-Host "Stopping miners..."
    if ($jobs.Count -gt 0) {
        Stop-Job -Job $jobs -ErrorAction SilentlyContinue
        Remove-Job -Job $jobs -Force -ErrorAction SilentlyContinue
    }
}
