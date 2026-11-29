import hmac
import os
import secrets
import sqlite3
import time
from datetime import datetime, timezone
from functools import wraps
from flask import Flask, request, jsonify, render_template, abort, session

APP_DIR = os.path.dirname(os.path.abspath(__file__))
DB_PATH = os.environ.get("DB_PATH", os.path.join(APP_DIR, "data.sqlite3"))
API_TOKEN = os.environ.get("API_TOKEN", "CAMBIAR_TOKEN_LARGO_ANTES_DE_PUBLICAR")
MAX_POINTS = int(os.environ.get("MAX_POINTS", "2000"))

# --- Control remoto de bombas ---
# Si DASHBOARD_PASSWORD no está definida, el control queda desactivado
# y el dashboard funciona exactamente como antes (solo monitoreo).
DASHBOARD_PASSWORD = os.environ.get("DASHBOARD_PASSWORD", "")
SECRET_KEY = os.environ.get("SECRET_KEY") or secrets.token_hex(32)
COMMAND_TTL = 20  # segundos que una orden puede esperar al ESP32 antes de caducar
ALLOWED_ACTIONS = {"dose_sube", "dose_baja"}
_login_fails = []

app = Flask(__name__)
app.secret_key = SECRET_KEY
app.config.update(
    SESSION_COOKIE_HTTPONLY=True,
    SESSION_COOKIE_SAMESITE="Lax",
    SESSION_COOKIE_SECURE=bool(os.environ.get("RENDER")),
    PERMANENT_SESSION_LIFETIME=8 * 3600,
)

def db():
    conn = sqlite3.connect(DB_PATH)
    conn.row_factory = sqlite3.Row
    return conn

def init_db():
    os.makedirs(os.path.dirname(DB_PATH) or ".", exist_ok=True)
    with db() as conn:
        conn.execute("""
            CREATE TABLE IF NOT EXISTS measurements (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                timestamp TEXT NOT NULL,
                ph REAL NOT NULL,
                turbidity REAL NOT NULL,
                ph_adc INTEGER,
                turbidity_adc INTEGER,
                total_sube_ml REAL NOT NULL DEFAULT 0,
                total_baja_ml REAL NOT NULL DEFAULT 0,
                shots_sube INTEGER NOT NULL DEFAULT 0,
                shots_baja INTEGER NOT NULL DEFAULT 0,
                tanque_sube_ml REAL NOT NULL DEFAULT 500,
                tanque_baja_ml REAL NOT NULL DEFAULT 500
            )
        """)
        existing = {row["name"] for row in conn.execute("PRAGMA table_info(measurements)")}
        additions = {
            "total_sube_ml": "REAL NOT NULL DEFAULT 0",
            "total_baja_ml": "REAL NOT NULL DEFAULT 0",
            "shots_sube": "INTEGER NOT NULL DEFAULT 0",
            "shots_baja": "INTEGER NOT NULL DEFAULT 0",
            "tanque_sube_ml": "REAL NOT NULL DEFAULT 500",
            "tanque_baja_ml": "REAL NOT NULL DEFAULT 500",
        }
        for column, definition in additions.items():
            if column not in existing:
                conn.execute(f"ALTER TABLE measurements ADD COLUMN {column} {definition}")
        conn.execute("""
            CREATE TABLE IF NOT EXISTS commands (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                action TEXT NOT NULL,
                created INTEGER NOT NULL,
                status TEXT NOT NULL DEFAULT 'pending',
                result TEXT
            )
        """)
        conn.commit()

def require_token(fn):
    @wraps(fn)
    def wrapper(*args, **kwargs):
        supplied = request.headers.get("X-API-Key", "")
        if not API_TOKEN or supplied != API_TOKEN:
            return jsonify({"ok": False, "error": "unauthorized"}), 401
        return fn(*args, **kwargs)
    return wrapper

@app.get("/")
def dashboard():
    return render_template("index.html")

@app.get("/health")
def health():
    return jsonify({"ok": True, "service": "grupo8-piscina"})

@app.post("/api/measurements")
@require_token
def receive_measurement():
    data = request.get_json(silent=True) or {}
    try:
        ph = float(data["ph"])
        turbidity = float(data["turbidity"])
        ph_adc = int(data.get("ph_adc", 0))
        turbidity_adc = int(data.get("turbidity_adc", 0))
        total_sube_ml = float(data.get("total_sube_ml", 0))
        total_baja_ml = float(data.get("total_baja_ml", 0))
        shots_sube = int(data.get("shots_sube", 0))
        shots_baja = int(data.get("shots_baja", 0))
        tanque_sube_ml = float(data.get("tanque_sube_ml", 500))
        tanque_baja_ml = float(data.get("tanque_baja_ml", 500))
    except (KeyError, TypeError, ValueError):
        return jsonify({"ok": False, "error": "send ph and turbidity as numbers"}), 400

    if not (0.0 <= ph <= 14.0 and 0.0 <= turbidity <= 100.0):
        return jsonify({"ok": False, "error": "measurement out of range"}), 422
    if min(total_sube_ml, total_baja_ml, tanque_sube_ml, tanque_baja_ml) < 0 or min(shots_sube, shots_baja) < 0:
        return jsonify({"ok": False, "error": "consumption counters cannot be negative"}), 422

    # Confirmación opcional de una orden remota ejecutada por el ESP32
    cmd_id = data.get("cmd_id")
    cmd_result = str(data.get("cmd_result", ""))[:30]

    pending = None
    stamp = datetime.now(timezone.utc).isoformat(timespec="seconds")
    with db() as conn:
        conn.execute(
            """INSERT INTO measurements(
                timestamp, ph, turbidity, ph_adc, turbidity_adc,
                total_sube_ml, total_baja_ml, shots_sube, shots_baja,
                tanque_sube_ml, tanque_baja_ml
            ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)""",
            (stamp, ph, turbidity, ph_adc, turbidity_adc,
             total_sube_ml, total_baja_ml, shots_sube, shots_baja,
             tanque_sube_ml, tanque_baja_ml)
        )
        conn.execute("""
            DELETE FROM measurements
            WHERE id NOT IN (
                SELECT id FROM measurements ORDER BY id DESC LIMIT ?
            )
        """, (MAX_POINTS,))
        if isinstance(cmd_id, int) and not isinstance(cmd_id, bool) and cmd_result:
            conn.execute(
                "UPDATE commands SET status='done', result=? WHERE id=? AND status='delivered'",
                (cmd_result, cmd_id)
            )
        conn.execute(
            "UPDATE commands SET status='expired' WHERE status='pending' AND created < ?",
            (int(time.time()) - COMMAND_TTL,)
        )
        pending = conn.execute(
            "SELECT id, action FROM commands WHERE status='pending' ORDER BY id LIMIT 1"
        ).fetchone()
        if pending:
            conn.execute("UPDATE commands SET status='delivered' WHERE id=?", (pending["id"],))
        conn.commit()

    response = {"ok": True, "timestamp": stamp}
    if pending:
        response["command"] = {"id": pending["id"], "action": pending["action"]}
    return jsonify(response), 201

@app.get("/api/latest")
def latest():
    with db() as conn:
        row = conn.execute(
            "SELECT * FROM measurements ORDER BY id DESC LIMIT 1"
        ).fetchone()
    return jsonify(dict(row) if row else {"timestamp": None, "ph": None, "turbidity": None})

@app.get("/api/history")
def history():
    try:
        limit = max(1, min(int(request.args.get("limit", "120")), 1000))
    except ValueError:
        limit = 120
    with db() as conn:
        rows = conn.execute(
            "SELECT timestamp, ph, turbidity FROM measurements ORDER BY id DESC LIMIT ?",
            (limit,)
        ).fetchall()
    return jsonify([dict(r) for r in reversed(rows)])

# ---------------- Control remoto (requiere clave del dashboard) ----------------

def control_enabled():
    return bool(DASHBOARD_PASSWORD)

def require_login(fn):
    @wraps(fn)
    def wrapper(*args, **kwargs):
        if not control_enabled() or not session.get("auth"):
            return jsonify({"ok": False, "error": "unauthorized"}), 401
        return fn(*args, **kwargs)
    return wrapper

@app.get("/api/session")
def session_info():
    return jsonify({"control_enabled": control_enabled(), "auth": bool(session.get("auth"))})

@app.post("/api/login")
def login():
    if not control_enabled():
        return jsonify({"ok": False, "error": "control_disabled"}), 403
    now = time.time()
    _login_fails[:] = [t for t in _login_fails if now - t < 300]
    if len(_login_fails) >= 5:
        return jsonify({"ok": False, "error": "too_many_attempts"}), 429
    password = (request.get_json(silent=True) or {}).get("password", "")
    if not isinstance(password, str) or not hmac.compare_digest(
        password.encode(), DASHBOARD_PASSWORD.encode()
    ):
        _login_fails.append(now)
        return jsonify({"ok": False, "error": "wrong_password"}), 401
    session.clear()
    session["auth"] = True
    session.permanent = True
    return jsonify({"ok": True})

@app.post("/api/logout")
def logout():
    session.clear()
    return jsonify({"ok": True})

@app.post("/api/control")
@require_login
def send_control():
    action = (request.get_json(silent=True) or {}).get("action")
    if not isinstance(action, str) or action not in ALLOWED_ACTIONS:
        return jsonify({"ok": False, "error": "invalid_action"}), 400
    now = int(time.time())
    with db() as conn:
        conn.execute(
            "UPDATE commands SET status='expired' WHERE status='pending' AND created < ?",
            (now - COMMAND_TTL,)
        )
        if conn.execute("SELECT 1 FROM commands WHERE status IN ('pending','delivered')").fetchone():
            return jsonify({"ok": False, "error": "command_pending"}), 409
        cur = conn.execute("INSERT INTO commands(action, created) VALUES (?, ?)", (action, now))
        conn.commit()
    return jsonify({"ok": True, "id": cur.lastrowid}), 202

@app.get("/api/control/last")
@require_login
def last_control():
    with db() as conn:
        row = conn.execute("SELECT * FROM commands ORDER BY id DESC LIMIT 1").fetchone()
    if not row:
        return jsonify({"id": None})
    status = row["status"]
    age = int(time.time()) - row["created"]
    if status == "pending" and age > COMMAND_TTL:
        status = "expired"
    return jsonify({"id": row["id"], "action": row["action"], "status": status,
                    "result": row["result"], "age": age})

init_db()

if __name__ == "__main__":
    port = int(os.environ.get("PORT", "10000"))
    app.run(host="0.0.0.0", port=port)
