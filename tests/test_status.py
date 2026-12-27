#!/usr/bin/env python3
import base64, json, os, re, shutil, subprocess, sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
pwsh = os.environ.get("PWSH") or shutil.which("pwsh")
if not pwsh and Path("/workspace/tools/pwsh/pwsh").exists():
    pwsh = "/workspace/tools/pwsh/pwsh"
if not pwsh:
    sys.exit("PowerShell (pwsh) is required for this test.")

source = (root / "native/main.cpp").read_text()

def extract(action):
    a = source.index('if (action == "' + action + '")')
    a = source.index("std::wstring ps =", a)
    b = source.index("PsResult r = RunPowerShellEncoded(ps", a)
    return "".join(json.loads(m) for m in re.findall(r'L("(?:[^"\\]|\\.)*")', source[a:b]))

a = source.index("std::wstring full =")
b = source.index("+ script;", a)
prefix = "".join(json.loads(m) for m in re.findall(r'L("(?:[^"\\]|\\.)*")', source[a:b]))

def run(script):
    encoded = base64.b64encode((prefix + script).encode("utf-16le")).decode()
    return subprocess.run([pwsh, "-NoProfile", "-NonInteractive", "-EncodedCommand", encoded],
                          capture_output=True, text=True, encoding="utf-8", timeout=60)

status = extract("checkReadiness")
diag = extract("runDiagnostics")

def status_case(name, active, expected_fw, expected_av, defender="$true", com="$null", netsh="", local="$null", av="$null"):
    mock = f"""
function Get-NetAdapter {{ [pscustomobject]@{{Name='Wi-Fi';Status='Up'}} }}
function Get-NetFirewallProfile {{
 param($PolicyStore,$ErrorAction)
 if ($PolicyStore -eq 'ActiveStore') {{ {active} }} else {{ {local} }}
}}
function New-Object {{ param($ComObject) {com} }}
function netsh.exe {{ {netsh} }}
function Get-MpComputerStatus {{ [pscustomobject]@{{RealTimeProtectionEnabled=({defender})}} }}
function Get-CimInstance {{ {av} }}
function Get-ItemProperty {{ $null }}
"""
    r = run(mock + status)
    lines = r.stdout.strip().splitlines()
    ok = (r.returncode == 0 and len(lines) == 4
          and lines[0] == "• 네트워크 연결: Wi-Fi"
          and lines[1] == "• Windows 방화벽: " + expected_fw
          and lines[2] == "• 백신 실시간 보호: " + expected_av
          and "CLIXML" not in r.stdout + r.stderr)
    if not ok:
        print("FAIL", name, "\n", r.returncode, r.stdout, r.stderr)
        sys.exit(1)
    print("PASS", name)

def profiles(d, p, u):
    return "@(" + ",".join(
        "[pscustomobject]@{Name='%s';Enabled=%s}" % (n, v)
        for n, v in zip(["Domain", "Private", "Public"], [d, p, u])) + ")"

all_on = "활성 (Domain, Private, Public)"
av_on = "실시간 보호 활성"
status_case("firewall boolean and numeric values", profiles("$true", "1", "'True'"), all_on, av_on)
status_case("mixed firewall profiles", profiles("'True'", "'False'", "0"),
            "활성 (Domain) / 비활성 (Private, Public)", av_on)
status_case("all firewall profiles disabled", profiles("$false", "$false", "$false"),
            "비활성 (Domain, Private, Public)", av_on)

com = """Add-Type -TypeDefinition 'public class FakeFirewall { public bool FirewallEnabled(int id) { return true; } }'
return [FakeFirewall]::new()"""
status_case("NotConfigured falls back to firewall COM", profiles("'NotConfigured'", "2", "$null"),
            all_on, av_on, com=com)

netsh = """'Domain Profile Settings:'
'----------------------------------------------------------------------'
'State                                 ON'
'개인 프로필 설정:'
'----------------------------------------------------------------------'
'상태                                  켜짐'
'Public Profile Settings:'
'----------------------------------------------------------------------'
'State                                 OFF'"""
status_case("localized netsh fallback", "throw 'unavailable'",
            "활성 (Domain, Private) / 비활성 (Public)", av_on, netsh=netsh)
status_case("local firewall fallback", "throw 'unavailable'", all_on, av_on,
            local=profiles("$true", "$true", "$true"))
status_case("unknown firewall and antivirus", "throw 'unavailable'", "확인 필요",
            "확인 불가 (점검 필요)", defender="$null")
status_case("third-party antivirus active", profiles("1","1","1"), all_on,
            "실시간 보호 활성 (School AV)", defender="$false",
            av="[pscustomobject]@{displayName='School AV';productState=266240}")
status_case("antivirus actually disabled", profiles("1","1","1"), all_on,
            "비활성 (점검 필요)", defender="$false",
            av="[pscustomobject]@{displayName='School AV';productState=262144}")

mock_diag = r"""
function Get-NetAdapter {
 [pscustomobject]@{Name='Wi-Fi';Status='Up';ifIndex=1;LinkSpeed='1 Gbps'}
}
function Get-NetIPConfiguration {
 [pscustomobject]@{
  IPv4Address=@([pscustomobject]@{IPAddress='10.45.9.20'})
  IPv4DefaultGateway=@([pscustomobject]@{NextHop='10.45.9.254'})
  DNSServer=@([pscustomobject]@{AddressFamily=2;ServerAddresses=@('210.220.163.82')})
 }
}
function Test-Connection { $true }
function Invoke-WebRequest { [pscustomobject]@{StatusCode=200} }
function Get-NetIPAddress { }
function Get-Service { [pscustomobject]@{Status='Running'} }
function Get-Printer { [pscustomobject]@{Name='Test Printer'} }
function Get-PrintJob {
 Write-Progress -Activity 'printer' -Status 'checking'
 Write-Warning 'hidden warning'
 Write-Information 'hidden information'
}
"""
r = run(mock_diag + diag)
if r.returncode != 0:
    print(r.stdout, r.stderr)
    sys.exit(1)
data = json.loads(r.stdout)
assert data["ok"] is True, data
for key in ["nic", "ip", "gw", "net", "dup", "spool"]:
    assert data["data"][key + "Status"] == "ok", data
    assert data["data"][key + "Val"], data
# Some PowerShell versions still serialize information records to stderr.
# The native runner discards stderr on success.
assert 'S="progress"' not in r.stderr, r.stderr
assert 'S="warning"' not in r.stderr, r.stderr
assert "CLIXML" not in r.stdout
print("PASS diagnostics returns clean JSON for all six cards")
if len(sys.argv) > 1:
    Path(sys.argv[1]).write_text(r.stdout)

r = run("Write-Output ('{0},{1},{2}' -f $ProgressPreference,$InformationPreference,$WarningPreference)")
assert r.stdout.strip() == "SilentlyContinue,SilentlyContinue,SilentlyContinue", r
print("PASS central PowerShell preferences")
