# Online Auction System — Run guide

## 1. Start the Linux server in GitHub Codespaces

### 1a. Build the server

```sh
make BUILD=build-linux all
```

### 1b. Start Tailscale in Codespaces (no `sudo` needed)

Download the latest Linux `amd64` Tailscale static binaries and run `tailscaled` in userspace networking mode. In this mode, Tailscale automatically forwards incoming TCP traffic on `<TAILSCALE_IP>:9000` to `127.0.0.1:9000`.

```sh
mkdir -p /tmp/tailscale /tmp/ts-state
ts_pkg=$(curl -fsSL "https://pkgs.tailscale.com/stable/?mode=json" | python3 -c "import json,sys; print(json.load(sys.stdin)['Tarballs']['amd64'])")
curl -fsSL -o /tmp/tailscale.tgz "https://pkgs.tailscale.com/stable/$ts_pkg"
tar -xzf /tmp/tailscale.tgz -C /tmp/tailscale --strip-components=1

/tmp/tailscale/tailscaled \
  --tun=userspace-networking \
  --state=/tmp/ts-state/tailscaled.state \
  --socket=/tmp/ts-state/tailscaled.sock > /tmp/ts-state/tailscaled.log 2>&1 &
```

Log in with the **same Tailscale account** used on your MacBook, then print the Codespace Tailscale IP:

```sh
/tmp/tailscale/tailscale --socket=/tmp/ts-state/tailscaled.sock up --hostname=auction-codespace
/tmp/tailscale/tailscale --socket=/tmp/ts-state/tailscaled.sock ip -4
```

Open the printed `https://login.tailscale.com/...` URL in your browser to approve the device. Note the `100.x.y.z` IP printed by `ip -4` — this is `<SERVER_IP>` in the steps below.

*(If you run both server and clients on the same Linux machine instead of Codespaces, skip step 1b and use `127.0.0.1` as `<SERVER_IP>`.)*

### 1c. Start the auction server

The server listens on `0.0.0.0:9000` by default. Using `--login-deadline-ms 180000` gives you three minutes to sign in during a demo (the default is 30 seconds).

```sh
demo_dir=$(mktemp -d)
./build-linux/auction_server --port 9000 --db "$demo_dir/auction.db" --login-deadline-ms 180000
```

Note: Because Tailscale userspace networking forwards traffic locally, the server log will show `peer=127.0.0.1:...` for clients connecting through Tailscale.

## 2. Start two clients on macOS

Make sure **Tailscale is running on your MacBook** and signed into the same Tailscale account as the Codespace.

Choose either the GUI or the terminal for each client. Both use the same C program (`auction_client`). On macOS, build it once from the project root:

```sh
make BUILD=build-macos client
```

### GUI

Install PySide6 once in a Python virtual environment. Reuse the existing environment if it is already available.

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r client/gui/requirements.txt
```

Run this command in each of two macOS terminals, replacing `<SERVER_IP>` with your Codespace Tailscale IP (for example `100.x.y.z`):

```sh
.venv/bin/python client/gui/ui.py --client build-macos/auction_client --host <SERVER_IP> --port 9000 --connect
```

You can also start the GUI without `--connect`, type `<SERVER_IP>` in **Host** and `9000` in **Port**, and click **Connect**.
