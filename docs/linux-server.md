# Tessera sync server for Linux

This folder is a complete server. There is a download for 64-bit PCs (`linux-x64`) and
one for 64-bit ARM (`linux-arm64`). It needs a distribution with glibc 2.28 or later, such
as Debian 10, Ubuntu 20.04, Red Hat Enterprise Linux 8, Amazon Linux 2023, or anything
newer. That leaves out Alpine Linux. Nothing else has to be installed.

    tessera-sync-server   the server
    tessera-token         makes keys, and the access tokens that clients need

To check your download, run `sha256sum -c` on the `.sha256` file next to it on the
release page, with both files in one folder.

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

Clients connect to `wss://your-server-name:7800/tessera-sync`. If the machine has a firewall,
it has to let TCP port 7800 through.

## Start it with Linux

This is for a distribution with systemd, which is nearly all of them. Stop the server if
it is running. The commands below make a service that starts whenever Linux starts. It
runs as a user of its own, `tessera`, which can only write to its databases in
`/var/lib/tessera`. They are new ones: what you tried in `data` stays where it is.

```sh
sudo install tessera-sync-server /usr/local/bin/
sudo install -d /etc/tessera
sudo install -m 644 public.pem /etc/tessera/
sudo useradd --system --user-group --home-dir /var/lib/tessera --shell /sbin/nologin tessera
sudo tee /etc/systemd/system/tessera-sync-server.service > /dev/null <<'EOF'
[Unit]
Description=Tessera sync server
Wants=network-online.target
After=network-online.target

[Service]
ExecStart=/usr/local/bin/tessera-sync-server --root /var/lib/tessera --public-key /etc/tessera/public.pem
User=tessera
StateDirectory=tessera
StateDirectoryMode=0700
LimitNOFILE=65536
Restart=on-failure
NoNewPrivileges=yes
PrivateTmp=yes
ProtectHome=yes
ProtectSystem=strict

[Install]
WantedBy=multi-user.target
EOF
sudo systemctl daemon-reload
sudo systemctl enable --now tessera-sync-server
```

`systemctl status tessera-sync-server` shows whether it runs, and
`sudo journalctl -u tessera-sync-server` what it says. `sudo systemctl stop
tessera-sync-server` stops it.

If other machines connect, put the certificate and its key where the server can read them:

```sh
sudo install -m 644 certificate-chain.pem /etc/tessera/
sudo install -m 640 -g tessera certificate-key.pem /etc/tessera/
```

Then add this to the end of the line that starts with `ExecStart` in
`/etc/systemd/system/tessera-sync-server.service`:

```text
--listen 0.0.0.0 --tls-cert /etc/tessera/certificate-chain.pem --tls-key /etc/tessera/certificate-key.pem
```

And make it take effect:

```sh
sudo systemctl daemon-reload
sudo systemctl restart tessera-sync-server
```

## Upgrade it

Read the changelog first: it says what to back up, and whether clients need to be upgraded
at the same time. Then, in the folder of the new version:

```sh
sudo systemctl stop tessera-sync-server
sudo install tessera-sync-server /usr/local/bin/
sudo systemctl start tessera-sync-server
```

The changelog, the source code and the rest of the documentation are at
https://github.com/satishbabariya/tessera.
