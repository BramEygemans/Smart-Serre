from flask import Flask, request, jsonify
import sqlite3
from datetime import datetime

app = Flask(__name__)

DATABASE = "metingen.db"


def init_db():
    with sqlite3.connect(DATABASE) as conn:
        conn.execute("""
            CREATE TABLE IF NOT EXISTS metingen (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                tijdstip TEXT NOT NULL,
                bodemvocht REAL,
                licht REAL,
                temperatuur REAL
            )
        """)


@app.route("/api/metingen", methods=["POST"])
def ontvang_meting():
    data = request.get_json()

    if not data:
        return jsonify({"fout": "Geen JSON ontvangen"}), 400

    try:
        bodemvocht = float(data["bodemvocht"])
        licht = float(data["licht"])
        temperatuur = float(data["temperatuur"])

        tijdstip = datetime.now().astimezone().isoformat(
            timespec="seconds"
        )

        with sqlite3.connect(DATABASE) as conn:
            conn.execute("""
                INSERT INTO metingen
                (tijdstip, bodemvocht, licht, temperatuur)
                VALUES (?, ?, ?, ?)
            """, (tijdstip, bodemvocht, licht, temperatuur))

        return jsonify({"status": "opgeslagen"}), 201

    except (KeyError, TypeError, ValueError):
        return jsonify({"fout": "Ongeldige meetgegevens"}), 400


@app.route("/api/metingen", methods=["GET"])
def geef_metingen():
    with sqlite3.connect(DATABASE) as conn:
        conn.row_factory = sqlite3.Row
        rows = conn.execute("""
            SELECT * FROM metingen
            ORDER BY id DESC
            LIMIT 100
        """).fetchall()

    return jsonify([dict(row) for row in rows])


@app.route("/health", methods=["GET"])
def health():
    return jsonify({"status": "online"})


if __name__ == "__main__":
    init_db()
    app.run(host="0.0.0.0", port=5000)