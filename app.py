import os
import sqlite3
from datetime import datetime, timezone
from functools import wraps
from flask import Flask, request, jsonify, render_template, abort

APP_DIR = os.path.dirname(os.path.abspath(__file__))
DB_PATH = os.environ.get("DB_PATH", os.path.join(APP_DIR, "data.sqlite3"))
API_TOKEN = os.environ.get("API_TOKEN", "CAMBIAR_TOKEN_LARGO_ANTES_DE_PUBLICAR")
MAX_POINTS = int(os.environ.get("MAX_POINTS", "2000"))

app = Flask(__name__)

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
        conn.commit()

    return jsonify({"ok": True, "timestamp": stamp}), 201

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

init_db()

if __name__ == "__main__":
    port = int(os.environ.get("PORT", "10000"))
    app.run(host="0.0.0.0", port=port)
