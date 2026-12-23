"""Spotify OAuth2 PKCE login flow (stdlib only) for round-widget provisioning."""

from __future__ import annotations

import base64
import hashlib
import html
import json
import secrets
import threading
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from http.server import BaseHTTPRequestHandler, HTTPServer
from typing import Any, Callable, Dict, Optional, Tuple

SPOTIFY_AUTHORIZE_URL = "https://accounts.spotify.com/authorize"
SPOTIFY_TOKEN_URL = "https://accounts.spotify.com/api/token"
DEFAULT_SCOPE = "user-read-currently-playing"


def generate_pkce_pair() -> Tuple[str, str]:
    """Return (code_verifier, code_challenge) using RFC 7636 S256."""
    verifier = secrets.token_urlsafe(64)[:96]
    digest = hashlib.sha256(verifier.encode("ascii")).digest()
    challenge = base64.urlsafe_b64encode(digest).rstrip(b"=").decode("ascii")
    return verifier, challenge


def build_authorize_url(
    client_id: str,
    redirect_uri: str,
    code_challenge: str,
    state: str,
    scope: str = DEFAULT_SCOPE,
) -> str:
    params = {
        "client_id": client_id,
        "response_type": "code",
        "redirect_uri": redirect_uri,
        "code_challenge_method": "S256",
        "code_challenge": code_challenge,
        "state": state,
        "scope": scope,
    }
    return f"{SPOTIFY_AUTHORIZE_URL}?{urllib.parse.urlencode(params)}"


def exchange_code_for_tokens(
    client_id: str,
    code: str,
    redirect_uri: str,
    code_verifier: str,
    token_url: str = SPOTIFY_TOKEN_URL,
) -> Dict[str, Any]:
    form = urllib.parse.urlencode(
        {
            "client_id": client_id,
            "grant_type": "authorization_code",
            "code": code,
            "redirect_uri": redirect_uri,
            "code_verifier": code_verifier,
        }
    ).encode("utf-8")

    req = urllib.request.Request(token_url, data=form, method="POST")
    req.add_header("Content-Type", "application/x-www-form-urlencoded")
    try:
        with urllib.request.urlopen(req, timeout=15.0) as resp:
            payload = json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        err_body = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Spotify token exchange failed (HTTP {exc.code}): {err_body}") from exc

    if not payload.get("refresh_token"):
        raise RuntimeError("Spotify token response did not include a refresh_token")
    return payload


def run_pkce_login(
    client_id: str,
    callback_port: int = 8888,
    open_browser: bool = True,
    timeout_s: float = 180.0,
    token_url: str = SPOTIFY_TOKEN_URL,
    log_fn: Optional[Callable[[str], None]] = None,
) -> Dict[str, Any]:
    """Run local OAuth2 PKCE flow on 127.0.0.1 and return client_id + refresh_token."""
    if not client_id.strip():
        raise ValueError("Spotify client_id must not be empty")

    redirect_uri = f"http://127.0.0.1:{callback_port}/callback"
    verifier, challenge = generate_pkce_pair()
    state = secrets.token_urlsafe(24)
    auth_url = build_authorize_url(client_id, redirect_uri, challenge, state)

    result: Dict[str, Any] = {}
    done = threading.Event()

    class CallbackHandler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args: Any) -> None:  # noqa: A002
            return

        def _reply_html(self, status: int, title: str, body: str) -> None:
            page = (
                "<!doctype html><html><meta charset='utf-8'>"
                f"<title>{html.escape(title)}</title>"
                "<body style='font-family:system-ui,sans-serif;background:#0b0e14;color:#f4f7fb;"
                "display:grid;place-items:center;min-height:90vh;margin:0'>"
                f"<div style='max-width:440px;padding:28px;border-radius:16px;background:#141a24;"
                f"border:1px solid #263042'><h2>{html.escape(title)}</h2>"
                f"<p style='color:#9fb0c8'>{html.escape(body)}</p></div></body></html>"
            ).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(page)))
            self.end_headers()
            self.wfile.write(page)

        def do_GET(self) -> None:  # noqa: N802
            parsed = urllib.parse.urlparse(self.path)
            if parsed.path != "/callback":
                self._reply_html(404, "Not found", "Expected /callback")
                return
            qs = urllib.parse.parse_qs(parsed.query)
            err = qs.get("error", [None])[0]
            got_state = qs.get("state", [None])[0]
            code = qs.get("code", [None])[0]

            if err:
                result["error"] = f"Spotify authorization error: {err}"
                self._reply_html(400, "Spotify authorization failed", result["error"])
                done.set()
                return
            if got_state != state:
                result["error"] = "OAuth state mismatch"
                self._reply_html(400, "Spotify authorization failed", result["error"])
                done.set()
                return
            if not code:
                result["error"] = "Missing authorization code"
                self._reply_html(400, "Spotify authorization failed", result["error"])
                done.set()
                return

            result["code"] = code
            self._reply_html(
                200,
                "Spotify connected to round-widget",
                "You can close this tab and return to the terminal.",
            )
            done.set()

    server = HTTPServer(("127.0.0.1", callback_port), CallbackHandler)
    actual_port = server.server_address[1]
    if actual_port != callback_port:
        redirect_uri = f"http://127.0.0.1:{actual_port}/callback"
        auth_url = build_authorize_url(client_id, redirect_uri, challenge, state)

    thread = threading.Thread(target=server.serve_forever, name="spotify-oauth-cb", daemon=True)
    thread.start()

    try:
        if log_fn:
            log_fn(f"Redirect URI (register in Spotify Dashboard): {redirect_uri}")
            log_fn(f"Authorize URL: {auth_url}")
        if open_browser:
            webbrowser.open(auth_url)

        if not done.wait(timeout=timeout_s):
            raise TimeoutError(f"Timed out after {int(timeout_s)}s waiting for Spotify callback")
        if "error" in result:
            raise RuntimeError(result["error"])

        tokens = exchange_code_for_tokens(
            client_id=client_id,
            code=result["code"],
            redirect_uri=redirect_uri,
            code_verifier=verifier,
            token_url=token_url,
        )
        return {
            "client_id": client_id,
            "refresh_token": tokens["refresh_token"],
            "scope": tokens.get("scope", DEFAULT_SCOPE),
        }
    finally:
        server.shutdown()
        server.server_close()
