# Online Auction System — Run guide

## 1. Start the Linux server in GitHub Codespaces

### 1a. Build the server

```sh
make BUILD=build-linux all
```

### 1b. First-time Tailscale setup (run ONCE — creates only ONE machine)

Store the Tailscale binaries and `tailscaled.state` in `/workspaces/.tailscale` (outside the git repo, on the persistent Codespaces disk — **not** in `/tmp`). Keeping `tailscaled.state` ensures Tailscale always reuses the **same machine and IP** instead of creating a new machine after restarts.

```sh
mkdir -p /workspaces/.tailscale
chmod 700 /workspaces/.tailscale

ts_pkg=$(curl -fsSL "https://pkgs.tailscale.com/stable/?mode=json" | python3 -c "import json,sys; print(json.load(sys.stdin)['Tarballs']['amd64'])")
curl -fsSL -o /tmp/tailscale.tgz "https://pkgs.tailscale.com/stable/$ts_pkg"
tar -xzf /tmp/tailscale.tgz -C /workspaces/.tailscale --strip-components=1
rm -f /tmp/tailscale.tgz

/workspaces/.tailscale/tailscaled \
  --tun=userspace-networking \
  --state=/workspaces/.tailscale/tailscaled.state \
  --socket=/tmp/tailscaled.sock > /tmp/tailscaled.log 2>&1 &
```

Log in **once** with the **same Tailscale account** used on your MacBook, then print the fixed Tailscale IP:

```sh
/workspaces/.tailscale/tailscale --socket=/tmp/tailscaled.sock up --hostname=auction-codespace
/workspaces/.tailscale/tailscale --socket=/tmp/tailscaled.sock ip -4
```

Open the printed `https://login.tailscale.com/...` URL in your browser to approve the device. Note the `100.x.y.z` IP printed by `ip -4` — this is `<SERVER_IP>` in the steps below.

*(Tip: If you already have extra old `auction-codespace` entries from earlier runs, delete them once in the Tailscale Admin Console at https://login.tailscale.com/admin/machines.)*

### 1c. After a Codespace restart (reuses the SAME machine — do NOT run `tailscale up` again)

When the Codespace restarts, `/workspaces/.tailscale/tailscaled.state` is still saved. Just start `tailscaled` again — it automatically reconnects as the **exact same machine and IP** without creating a new one:

```sh
pgrep -x tailscaled >/dev/null || /workspaces/.tailscale/tailscaled \
  --tun=userspace-networking \
  --state=/workspaces/.tailscale/tailscaled.state \
  --socket=/tmp/tailscaled.sock > /tmp/tailscaled.log 2>&1 &

/workspaces/.tailscale/tailscale --socket=/tmp/tailscaled.sock ip -4
```

*(If you run both server and clients on the same Linux machine instead of Codespaces, skip Tailscale and use `127.0.0.1` as `<SERVER_IP>`.)*

### 1d. Start the auction server

The server listens on `0.0.0.0:9000` by default. Using `--login-deadline-ms 180000` gives you three minutes to sign in during a demo (the default is 30 seconds).

```sh
./build-linux/auction_server --port 9000 --db "/Users/ghosteater1311/Desktop/HUST/GHWorkspace/Network-Programming_Auction-Application/database" --login-deadline-ms 180000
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
