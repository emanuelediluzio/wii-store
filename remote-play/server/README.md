# server

`wii_wake_server.py` is a minimal WC24 server for the home computer. It needs only Python 3.8+.

Start both servers now and at every boot (Linux with systemd, no root):

```bash
sh server/install-services.sh <your Wii's 16-digit friend code>
```

When **armed**, it hands out one **boot mail** with a `NANDBOOTINFO` attachment at the Wii's next request, then disarms itself.

## Control

From home or from your tailnet (Tailscale):

```bash
curl -X POST http://<server>:8080/arm      # turn on at the next check
curl -X POST http://<server>:8080/disarm   # cancel
curl http://<server>:8080/status
```

To have the Wii go back to standby after syncing, arm it through the sync server instead:

```bash
curl -X POST -H "Content-Type: application/json" -d "{}" http://<server>:8091/api/v1/wake
```

> The servers have no password: keep them on your home network and tailnet, never on the internet.

## The two ways

| | A: WC24 download list | B: mail server |
|---|---|---|
| Endpoint | `GET /bootmail` | `POST /cgi-bin/check.cgi`, `receive.cgi`, `delete.cgi` |
| On the Wii | one entry in `nwc24dl.bin`, added by `wii-waketask` | URLs in `nwc24msg.cfg` pointed here |
| Polling | every 2 minutes requested, gaps of up to about 12 seen | interval given by `check.cgi`, not always followed |
| Wakes a real Wii? | ✅ **yes** | ❌ no: the mail is downloaded and then discarded |

Use `--list-only`: orders go out only through way A, and the normal mail always answers "no mail".
