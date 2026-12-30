"""Run a command on the user-provided Linux build server.

Credentials come from environment variables (or ~/.dsh_server.json),
never hardcoded:

    DSH_SERVER_HOST   default 127.0.0.1
    DSH_SERVER_PORT   default 22
    DSH_SERVER_USER   default user
    DSH_SERVER_PASS   default empty (may be empty for key auth)
"""
import json
import os
import sys
from pathlib import Path

import paramiko


def _load_creds():
    host = os.environ.get("DSH_SERVER_HOST", "127.0.0.1")
    port = int(os.environ.get("DSH_SERVER_PORT", "22"))
    user = os.environ.get("DSH_SERVER_USER", "user")
    pw = os.environ.get("DSH_SERVER_PASS", "")
    cfg = Path.home() / ".dsh_server.json"
    if cfg.exists() and host == "127.0.0.1" and user == "user":
        try:
            data = json.loads(cfg.read_text(encoding="utf-8"))
            host = data.get("host", host)
            port = int(data.get("port", port))
            user = data.get("user", user)
            pw = data.get("password", pw)
        except Exception:
            pass
    return host, port, user, pw


HOST, PORT, USER, PW = _load_creds()


def run(cmd: str, timeout: int = 120) -> tuple[int, str, str]:
    """Execute `cmd` on the build server, return (rc, stdout, stderr)."""
    cli = paramiko.SSHClient()
    cli.set_missing_host_key_policy(paramiko.AutoAddPolicy())
    cli.connect(HOST, port=PORT, username=USER, password=PW,
                timeout=10, banner_timeout=10)
    try:
        _, out, err = cli.exec_command(cmd, timeout=timeout)
        o = out.read().decode("utf-8", "replace")
        e = err.read().decode("utf-8", "replace")
        rc = out.channel.recv_exit_status()
        return rc, o, e
    finally:
        cli.close()


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: linux_run.py <command> [timeout]")
        raise SystemExit(2)
    timeout = int(sys.argv[2]) if len(sys.argv) > 2 else 120
    rc, out, err = run(sys.argv[1], timeout)
    print(out, end="")
    if err:
        print("[stderr]", err, file=sys.stderr)
    raise SystemExit(rc)
