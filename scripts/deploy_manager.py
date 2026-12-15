#!/usr/bin/env python3
"""Publish a verified Manager build to a configured Windows OpenSSH host.

The target is private to the build machine. No launch, service registration,
firmware operations, persistent script, or saved credentials on the target.
"""
import hashlib
import json
from pathlib import Path
import re
import secrets
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
CONFIG = Path.home() / ".config/k1maxmanager/deploy.json"
EXE = "K1MaxManager.exe"
# The only substitutions are a generated hexadecimal nonce and SHA-256.
PUBLISH = r"""& {
$ErrorActionPreference = 'Stop'
$source = Join-Path $HOME 'k1-@ID@.tmp'
$dir = 'C:\Program Files\K1MaxManager'
$dest = Join-Path $dir 'K1MaxManager.exe'
$stage = Join-Path $dir 'k1-@ID@.new'
$backup = Join-Path $dir 'k1-@ID@.old'
$want = '@HASH@'
$step = 'checking the upload'
try {
    if ((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $want) { throw 'upload' }
    $step = 'checking Program Files permissions'
    if (!(Test-Path -LiteralPath $dir)) {
        $null = New-Item -ItemType Directory -Path $dir
        $acl = Get-Acl -LiteralPath $dir
        $acl.SetOwner([System.Security.Principal.SecurityIdentifier]::new('S-1-5-32-544'))
        Set-Acl -LiteralPath $dir -AclObject $acl
    }
    $folder = Get-Item -LiteralPath $dir -Force
    if (!$folder.PSIsContainer -or ($folder.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'folder' }
    $owner = (Get-Acl -LiteralPath $dir).GetOwner([System.Security.Principal.SecurityIdentifier]).Value
    if ($owner -notin @('S-1-5-32-544','S-1-5-18')) { throw 'owner' }
    $step = 'copying the manager'
    [IO.File]::Copy($source,$stage,$false)
    if ((Get-FileHash -LiteralPath $stage -Algorithm SHA256).Hash -ne $want) { throw 'copy' }
    $exists = Test-Path -LiteralPath $dest
    if ($exists) {
        $step = 'checking the existing manager'
        $item = Get-Item -LiteralPath $dest -Force
        if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.VersionInfo.OriginalFilename -ne 'K1MaxManager.exe') { throw 'foreign' }
        if ((Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ne $want) {
            $step = 'replacing the manager (close it if running)'
            [IO.File]::Replace($stage,$dest,$backup,$true)
        }
    } else {
        [IO.File]::Move($stage,$dest)
    }
    $step = 'verifying the installed manager'
    if ((Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash -ne $want) {
        if (Test-Path -LiteralPath $backup) { [IO.File]::Replace($backup,$dest,$null) }
        throw 'verification'
    }
    if (Test-Path -LiteralPath $backup) { [IO.File]::Delete($backup) }
    Write-Output "MANAGER-OK $want"
} catch {
    Write-Output "MANAGER-ERROR $step"
} finally {
    if (Test-Path -LiteralPath $stage) { [IO.File]::Delete($stage) }
    if (Test-Path -LiteralPath $source) { [IO.File]::Delete($source) }
}
}

"""


def target_config(path):
    config = json.loads(path.read_text())
    target = config.get("target", "")
    port = config.get("port", 22)
    if not re.fullmatch(r"(?:[\w.][\w.-]*@)?[\w][\w.-]*", target) or type(port) is not int or not 1 <= port <= 65535:
        raise ValueError("Invalid deployment target or port")
    return target, str(port)


def deploy():
    target, port = target_config(CONFIG)
    dist = ROOT / "dist"
    exe = dist / EXE
    digest = hashlib.sha256(exe.read_bytes()).hexdigest()
    if digest + "  " + EXE not in (dist / "SHA256SUMS").read_text().splitlines():
        raise ValueError("Build checksum missing or stale. Rebuild Manager first.")
    nonce = secrets.token_hex(16)
    opts = ["-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes", "-o", "ConnectTimeout=10"]
    copy = subprocess.run(["scp", "-q", *opts, "-P", port, exe, target+":k1-"+nonce+".tmp"],
                          capture_output=True, timeout=90)
    if copy.returncode:
        raise RuntimeError("Manager upload failed. Check the private SSH target, authentication and known hosts.")
    script = PUBLISH.replace("@ID@", nonce).replace("@HASH@", digest)
    result = subprocess.run(["ssh", *opts, "-p", port, target,
                             "powershell.exe -NoLogo -NoProfile -NonInteractive -Command -"],
                            input=script.encode("ascii"), capture_output=True, timeout=90)
    lines = result.stdout.decode("ascii", "ignore").splitlines()
    if result.returncode or "MANAGER-OK "+digest not in lines:
        step = next((x[14:] for x in lines if x.startswith("MANAGER-ERROR ")), "running the remote verification")
        raise RuntimeError("Deployment failed while "+step)
    print(r"Verified C:\Program Files\K1MaxManager\K1MaxManager.exe  SHA-256 "+digest)


if __name__ == "__main__":
    try:
        deploy()
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as exc:
        sys.exit("Deployment failed. Check private deployment configuration and SSH availability."
                 if isinstance(exc, (OSError, subprocess.TimeoutExpired)) else str(exc))
