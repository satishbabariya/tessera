# Tessera sync server for Windows

This folder is a complete server. It needs 64-bit Windows 10, Windows Server 2016 or
later, and nothing else has to be installed.

    tessera-sync-server.exe   the server
    tessera-token.exe         makes keys, and the access tokens that clients need

The commands below are for PowerShell, and assume that you copied the contents of this
folder to `C:\Tessera`. The programs are not signed, so Windows can warn about them the
first time. To check your download, compare the output of `Get-FileHash` for the zip file
with the `.sha256` file next to it on the release page. Then tell Windows that you trust
the programs:

```powershell
Unblock-File C:\Tessera\*.exe
```

## Start it

Make a key pair, and start the server with the public half:

```powershell
cd C:\Tessera
.\tessera-token.exe --generate-keys private.pem public.pem
mkdir data
.\tessera-sync-server.exe --root data --public-key public.pem
```

Only you and administrators can read `private.pem`. If you copy it somewhere else, check
who can read the copy.

It is running when it says "Listening on localhost:7800". Ctrl+C stops it. The databases
are in `data`.

## Let a client in

Every client needs an access token. In another window:

```powershell
cd C:\Tessera
.\tessera-token.exe --key private.pem --identity alice --expires-in 86400
```

This one is for the user "alice" and works for a day. Your application gives it to the
client, which connects to `ws://localhost:7800/tessera-sync`. Whoever has `private.pem` can make
tokens for anybody, so do not give it to clients. The server does not need it: keep it
on the machine that makes your tokens.

`tessera-token.exe --help` shows how to restrict a token to one database, or to
downloading.

## Let other machines connect

The server only accepts connections from the same machine, until you tell it otherwise.
Tokens travel over the connection, so it then wants a TLS certificate for the name of
your server, and its key, both as PEM files:

```powershell
.\tessera-sync-server.exe --root data --public-key public.pem `
    --listen 0.0.0.0 --tls-cert certificate-chain.pem --tls-key certificate-key.pem
```

Clients connect to `wss://your-server-name:7800/tessera-sync`. The Windows firewall has to let them
through, which an administrator allows with:

```powershell
New-NetFirewallRule -DisplayName 'Tessera sync server' -Direction Inbound `
    -Protocol TCP -LocalPort 7800 -Action Allow
```

## Start it with Windows

Stop the server if it is running. Then run this once, in a PowerShell window that you
opened with "Run as administrator". It makes a task that starts the server whenever
Windows starts, also when nobody signs in. The server runs as the restricted account
"Local Service", which can only write to `data` and `log`, and cannot read the private
key.

```powershell
cd C:\Tessera
mkdir data, log -Force
icacls . /inheritance:r /grant '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' '*S-1-5-19:(OI)(CI)RX'
icacls data /grant '*S-1-5-19:(OI)(CI)M'
icacls log /grant '*S-1-5-19:(OI)(CI)M'

$server = 'C:\Tessera\tessera-sync-server.exe --root C:\Tessera\data --public-key C:\Tessera\public.pem'
$action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument "/c $server 2>> C:\Tessera\log\server.log"
$settings = New-ScheduledTaskSettingsSet -ExecutionTimeLimit ([TimeSpan]::Zero) `
    -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
Register-ScheduledTask -TaskName 'Tessera sync server' -Action $action -Settings $settings `
    -Trigger (New-ScheduledTaskTrigger -AtStartup) `
    -Principal (New-ScheduledTaskPrincipal -UserId 'S-1-5-19' -LogonType ServiceAccount)
Start-ScheduledTask -TaskName 'Tessera sync server'
```

If other machines connect, `$server` needs all of the options for that, with full paths:

```powershell
$server = 'C:\Tessera\tessera-sync-server.exe --root C:\Tessera\data --public-key C:\Tessera\public.pem' +
    ' --listen 0.0.0.0 --tls-cert C:\Tessera\certificate-chain.pem --tls-key C:\Tessera\certificate-key.pem'
```

What the server says is in
`C:\Tessera\log\server.log`. `Stop-ScheduledTask` stops it, without letting it finish
what it is doing. That loses nothing that a client was told is stored.

## Upgrade it

Stop the server, replace the two programs, and start it again. Read the changelog first:
some releases need the clients to be upgraded at the same time.

The changelog, the source code and the rest of the documentation are at
https://github.com/satishbabariya/tessera.
