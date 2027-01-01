# Tessera sync server for macOS

This folder is a complete server. It needs a Mac with Apple silicon and macOS 14 or later,
and nothing else has to be installed.

    tessera-sync-server   the server
    tessera-token         makes keys, and the access tokens that clients need

The programs are not signed by a developer that Apple knows. If you downloaded them with a
browser, macOS refuses to open them, saying that it could not verify them. To check
your download, run `shasum -a 256 -c` on the `.sha256` file next to it on the release page,
with both files in one folder. Then tell macOS that you trust them, in this folder:

```sh
xattr -d com.apple.quarantine tessera-sync-server tessera-token
```

It says "No such xattr" if there was nothing to do, for instance because you downloaded
with `curl`.

## Start it

Make a key pair, and start the server with the public half:

```sh
./tessera-token --generate-keys private.pem public.pem
mkdir data
./tessera-sync-server --root data --public-key public.pem
```

Only you can read `private.pem`. If you copy it somewhere else, check who can read the
copy.

It is running when it says "Listening on localhost:7800". Ctrl+C stops it. The databases
are in `data`.

## Let a client in

Every client needs an access token. In another terminal, in the same folder:

```sh
./tessera-token --key private.pem --identity alice --expires-in 86400
```

This one is for the user "alice" and works for a day. Your application gives it to the
client, which connects to `ws://localhost:7800/tessera-sync`. Whoever has `private.pem` can make
tokens for anybody, so do not give it to clients. The server does not need it: keep it
on the machine that makes your tokens.

`./tessera-token --help` shows how to restrict a token to one database, or to
downloading.

## Let other machines connect

The server only accepts connections from the same machine, until you tell it otherwise.
Tokens travel over the connection, so it then wants a TLS certificate for the name of
your server, and its key, both as PEM files:

```sh
./tessera-sync-server --root data --public-key public.pem \
    --listen 0.0.0.0 --tls-cert certificate-chain.pem --tls-key certificate-key.pem
```

Clients connect to `wss://your-server-name:7800/tessera-sync`. If the firewall of macOS is
on, it asks whether the server may accept connections, or needs to be told so in System
Settings, under Network.

## Start it with macOS

Stop the server if it is running. The commands below make a service that starts whenever
macOS starts, also when nobody signs in. It runs as the restricted account `daemon`, which
can only write to `data` and `log` in `/usr/local/tessera`. The databases there are new
ones: what you tried in your own `data` stays where it is.

```sh
sudo mkdir -p /usr/local/tessera/data /usr/local/tessera/log
sudo install tessera-sync-server /usr/local/tessera/
sudo install -m 644 public.pem /usr/local/tessera/
sudo chown daemon /usr/local/tessera/data /usr/local/tessera/log
sudo chmod 700 /usr/local/tessera/data
sudo tee /Library/LaunchDaemons/tessera-sync-server.plist > /dev/null <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>tessera-sync-server</string>
    <key>ProgramArguments</key>
    <array>
        <string>/usr/local/tessera/tessera-sync-server</string>
        <string>--root</string>
        <string>/usr/local/tessera/data</string>
        <string>--public-key</string>
        <string>/usr/local/tessera/public.pem</string>
    </array>
    <key>UserName</key>
    <string>daemon</string>
    <key>StandardErrorPath</key>
    <string>/usr/local/tessera/log/server.log</string>
    <key>RunAtLoad</key>
    <true/>
    <key>KeepAlive</key>
    <true/>
    <key>SoftResourceLimits</key>
    <dict>
        <key>NumberOfFiles</key>
        <integer>65536</integer>
    </dict>
</dict>
</plist>
EOF
sudo launchctl bootstrap system /Library/LaunchDaemons/tessera-sync-server.plist
```

What the server says is in `/usr/local/tessera/log/server.log`. This stops it, until macOS
starts again or you run the last command above again:

```sh
sudo launchctl bootout system/tessera-sync-server
```

If other machines connect, put the certificate and its key where the server can read them:

```sh
sudo install -m 644 certificate-chain.pem /usr/local/tessera/
sudo install -m 600 -o daemon certificate-key.pem /usr/local/tessera/
```

Then stop the server, add this below the line with `public.pem` in
`/Library/LaunchDaemons/tessera-sync-server.plist`, and start it again:

```xml
        <string>--listen</string>
        <string>0.0.0.0</string>
        <string>--tls-cert</string>
        <string>/usr/local/tessera/certificate-chain.pem</string>
        <string>--tls-key</string>
        <string>/usr/local/tessera/certificate-key.pem</string>
```

## Upgrade it

Read the changelog first: it says what to back up, and whether clients need to be upgraded
at the same time. Then, in the folder of the new version:

```sh
sudo launchctl bootout system/tessera-sync-server
sudo install tessera-sync-server /usr/local/tessera/
sudo launchctl bootstrap system /Library/LaunchDaemons/tessera-sync-server.plist
```

The changelog, the source code and the rest of the documentation are at
https://github.com/satishbabariya/tessera.
