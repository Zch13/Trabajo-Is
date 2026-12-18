// SGCICT - Catálogo, reservas con prioridad UCO y estado de instrumentos
// Backend REST: Crow + ODPI-C (Oracle Instant Client)
#ifdef _WIN32
#define _WIN32_WINNT 0x0A00
#endif
#include <crow.h>
#include <dpi.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Binds = std::vector<std::pair<std::string, std::string>>;
using Rows  = std::vector<std::vector<std::string>>;

static const char* ISO = "'YYYY-MM-DD\"T\"HH24:MI'";

// ---------------------------------------------------------------- Oracle
class Db {
public:
    Db() {
        dpiErrorInfo err;
        if (dpiContext_createWithParams(DPI_MAJOR_VERSION, DPI_MINOR_VERSION,
                                        nullptr, &ctx_, &err) < 0)
            throw std::runtime_error(err.message);
        std::string u = env("ORA_USER"), p = env("ORA_PASS"), c = env("ORA_CONNECT");
        // Por defecto ODPI-C crea un pool de 1 sola conexión; la página hace
        // varias peticiones a la vez, así que ampliamos el pool.
        dpiPoolCreateParams pp;
        if (dpiContext_initPoolCreateParams(ctx_, &pp) < 0) fail();
        pp.minSessions = 2;
        pp.maxSessions = 10;
        pp.sessionIncrement = 1;
        pp.getMode = DPI_MODE_POOL_GET_WAIT;
        if (dpiPool_create(ctx_, u.c_str(), u.size(), p.c_str(), p.size(),
                           c.c_str(), c.size(), nullptr, &pp, &pool_) < 0)
            fail();
    }
    dpiConn* acquire() {
        dpiConn* conn;
        if (dpiPool_acquireConnection(pool_, nullptr, 0, nullptr, 0, nullptr,
                              &conn) < 0) fail();
        return conn;
    }
    [[noreturn]] void fail() {
        dpiErrorInfo e; dpiContext_getError(ctx_, &e);
        throw std::runtime_error(std::string(e.message, e.messageLength));
    }
private:
    static std::string env(const char* k) {
        const char* v = std::getenv(k);
        if (!v) throw std::runtime_error(std::string("Falta variable de entorno ") + k);
        return v;
    }
    dpiContext* ctx_ = nullptr;
    dpiPool* pool_ = nullptr;
};

// Una conexión = una transacción. Si no se hace commit(), se revierte.
class Tx {
public:
    explicit Tx(Db& db) : db_(db), conn_(db.acquire()) {}
    ~Tx() { dpiConn_rollback(conn_); dpiConn_release(conn_); }

    Rows query(const std::string& sql, const Binds& b = {}) {
        dpiStmt* st = run(sql, b);
        uint32_t ncols = 0;
        dpiStmt_getNumQueryColumns(st, &ncols);
        for (uint32_t i = 1; i <= ncols; ++i)
            if (dpiStmt_defineValue(st, i, DPI_ORACLE_TYPE_VARCHAR,
                                    DPI_NATIVE_TYPE_BYTES, 4000, 0, nullptr) < 0)
                db_.fail();
        Rows rows;
        int found = 0; uint32_t idx;
        while (true) {
            if (dpiStmt_fetch(st, &found, &idx) < 0) db_.fail();
            if (!found) break;
            std::vector<std::string> row;
            for (uint32_t i = 1; i <= ncols; ++i) {
                dpiNativeTypeNum t; dpiData* d;
                dpiStmt_getQueryValue(st, i, &t, &d);
                row.push_back(d->isNull ? "" :
                    std::string(dpiData_getBytes(d)->ptr, dpiData_getBytes(d)->length));
            }
            rows.push_back(std::move(row));
        }
        dpiStmt_release(st);
        return rows;
    }
    uint64_t exec(const std::string& sql, const Binds& b = {}) {
        dpiStmt* st = run(sql, b);
        uint64_t n = 0; dpiStmt_getRowCount(st, &n);
        dpiStmt_release(st);
        return n;
    }
    void commit() { if (dpiConn_commit(conn_) < 0) db_.fail(); }

private:
    dpiStmt* run(const std::string& sql, const Binds& b) {
        dpiStmt* st;
        if (dpiConn_prepareStmt(conn_, 0, sql.c_str(), sql.size(), nullptr, 0, &st) < 0)
            db_.fail();
        std::vector<dpiData> data(b.size());
        for (size_t i = 0; i < b.size(); ++i) {
            dpiData_setBytes(&data[i], const_cast<char*>(b[i].second.c_str()),
                             b[i].second.size());
            if (dpiStmt_bindValueByName(st, b[i].first.c_str(), b[i].first.size(),
                                        DPI_NATIVE_TYPE_BYTES, &data[i]) < 0) db_.fail();
        }
        uint32_t ncols;
        if (dpiStmt_execute(st, DPI_MODE_EXEC_DEFAULT, &ncols) < 0) db_.fail();
        return st;
    }
    Db& db_;
    dpiConn* conn_;
};

// ---------------------------------------------------------------- Utilidades
static crow::response json_err(int code, const std::string& msg) {
    crow::json::wvalue j; j["error"] = msg;
    crow::response r(code, j); r.set_header("Content-Type", "application/json");
    return r;
}
static crow::response json_ok(crow::json::wvalue&& j, int code = 200) {
    crow::response r(code, j); r.set_header("Content-Type", "application/json");
    return r;
}
static bool estado_valido(const std::string& e) {
    return e == "DISPONIBLE" || e == "RESERVADO" || e == "AVERIADO" || e == "MANTENIMIENTO";
}
static bool categoria_valida(const std::string& c) {
    return c == "ESPECTROMETRO" || c == "MICROSCOPIO_ELECTRONICO" ||
           c == "DIFRACTOMETRO_RX" || c == "CROMATOGRAFO";
}

// ---------------------------------------------------------------- Lógica de reserva
// Regla de prioridad:
//  - Solapan dos reservas -> gana la que tenga prioridad.
//  - Un usuario UCO desplaza a reservas EXTERNAS solo si reserva con >= 7 días
//    de antelación. Si reserva con menos antelación, la externa ya existente se respeta.
//  - Un usuario externo nunca desplaza a nadie.
//  - Entre usuarios del mismo tipo gana quien reservó primero.
struct ResultadoReserva { int http; std::string mensaje; long long id; };

static ResultadoReserva crear_reserva(Db& db, const std::string& instr,
                                      const std::string& user,
                                      const std::string& ini, const std::string& fin) {
    Tx tx(db);

    auto u = tx.query("SELECT tipo FROM usuario WHERE id = :u", {{"u", user}});
    if (u.empty()) return {404, "Usuario no encontrado", 0};
    const std::string tipo = u[0][0];
    if (tipo == "CONTABLE") return {403, "Este tipo de usuario no puede reservar", 0};
    const bool es_externo = (tipo == "EXTERNO");

    std::string ini_sql = std::string("TO_TIMESTAMP(:ini,") + ISO + ")";
    std::string fin_sql = std::string("TO_TIMESTAMP(:fin,") + ISO + ")";

    auto chk = tx.query(
        "SELECT CASE WHEN " + fin_sql + " > " + ini_sql + " THEN 1 ELSE 0 END, "
        "       CASE WHEN " + ini_sql + " > SYSTIMESTAMP THEN 1 ELSE 0 END, "
        "       CASE WHEN CAST(" + ini_sql + " AS DATE) - SYSDATE >= 7 THEN 1 ELSE 0 END "
        "FROM dual", {{"ini", ini}, {"fin", fin}});
    if (chk[0][0] != "1") return {400, "La hora de fin debe ser posterior a la de inicio", 0};
    if (chk[0][1] != "1") return {400, "La reserva debe empezar en el futuro", 0};
    const bool antelacion_7d = (chk[0][2] == "1");

    // Bloquea la fila del instrumento: serializa reservas concurrentes sobre él.
    auto inst = tx.query("SELECT estado FROM instrumento WHERE id = :i FOR UPDATE",
                         {{"i", instr}});
    if (inst.empty()) return {404, "Instrumento no encontrado", 0};
    if (inst[0][0] == "AVERIADO" || inst[0][0] == "MANTENIMIENTO")
        return {409, "El instrumento no está disponible (estado: " + inst[0][0] + ")", 0};

    auto conflictos = tx.query(
        "SELECT r.id, u.tipo FROM reserva r JOIN usuario u ON u.id = r.usuario_id "
        "WHERE r.instrumento_id = :i AND r.estado = 'CONFIRMADA' "
        "  AND r.inicio < " + fin_sql + " AND r.fin > " + ini_sql,
        {{"i", instr}, {"ini", ini}, {"fin", fin}});

    if (!conflictos.empty()) {
        bool todos_externos = true;
        for (auto& c : conflictos) if (c[1] != "EXTERNO") todos_externos = false;

        if (es_externo)
            return {409, "Franja ocupada. Un usuario externo no puede desplazar reservas.", 0};
        if (!todos_externos)
            return {409, "Franja ocupada por otro usuario de la UCO (gana quien reservó primero).", 0};
        if (!antelacion_7d)
            return {409, "Franja ocupada por una empresa externa. La prioridad UCO solo "
                         "aplica si se reserva con 7 días o más de antelación.", 0};

        for (auto& c : conflictos)
            tx.exec("UPDATE reserva SET estado = 'DESPLAZADA' WHERE id = :id", {{"id", c[0]}});
        // TODO: avisar por correo a las empresas desplazadas.
    }

    long long id = std::stoll(tx.query("SELECT seq_reserva.NEXTVAL FROM dual")[0][0]);
    tx.exec("INSERT INTO reserva (id, instrumento_id, usuario_id, inicio, fin) "
            "VALUES (:id, :i, :u, " + ini_sql + ", " + fin_sql + ")",
            {{"id", std::to_string(id)}, {"i", instr}, {"u", user},
             {"ini", ini}, {"fin", fin}});
    tx.commit();
    return {201, conflictos.empty() ? "Reserva confirmada"
                                    : "Reserva confirmada; se desplazó a una empresa externa", id};
}

// ---------------------------------------------------------------- Sesiones
// Las sesiones viven en memoria: al reiniciar el servidor hay que volver a entrar.
struct Sesion {
    long long id = 0;
    std::string nombre, tipo;
    std::chrono::steady_clock::time_point expira;
};
static std::mutex g_mx;
static std::map<std::string, Sesion> g_sesiones;
static const auto DURACION_SESION = std::chrono::hours(2);

static std::string token_nuevo() {
    std::random_device rd;
    char buf[40];
    unsigned a = rd(), b = rd(), c = rd(), d = rd();
    std::snprintf(buf, sizeof buf, "%08x%08x%08x%08x", a, b, c, d);
    return buf;
}
static std::string cookie_sid(const crow::request& req) {
    std::string c = req.get_header_value("Cookie");
    size_t p = 0;
    while ((p = c.find("sid=", p)) != std::string::npos) {
        if (p == 0 || c[p - 1] == ' ' || c[p - 1] == ';') {
            size_t ini = p + 4, fin = c.find(';', ini);
            return c.substr(ini, fin == std::string::npos ? std::string::npos : fin - ini);
        }
        p += 4;
    }
    return "";
}
static bool sesion_actual(const crow::request& req, Sesion& out) {
    std::string t = cookie_sid(req);
    if (t.empty()) return false;
    std::lock_guard<std::mutex> lk(g_mx);
    auto it = g_sesiones.find(t);
    if (it == g_sesiones.end()) return false;
    auto ahora = std::chrono::steady_clock::now();
    if (it->second.expira < ahora) { g_sesiones.erase(it); return false; }
    it->second.expira = ahora + DURACION_SESION;
    out = it->second;
    return true;
}
#define REQUIRE_LOGIN \
    Sesion ses; \
    if (!sesion_actual(req, ses)) return json_err(401, "Debes iniciar sesión");
#define REQUIRE_ADMIN \
    REQUIRE_LOGIN \
    if (ses.tipo != "ADMIN") return json_err(403, "Solo el administrador puede hacer esto");

// ---------------------------------------------------------------- Servidor
int run() {
    Db db;
    crow::SimpleApp app;

    CROW_ROUTE(app, "/")([]() {
        std::ifstream f("static/index.html", std::ios::binary);
        if (!f) {
            return crow::response(404, "No se encuentra el archivo: " +
                std::filesystem::absolute("static/index.html").string());
        }
        std::stringstream ss;
        ss << f.rdbuf();
        crow::response r(200, ss.str());
        r.set_header("Content-Type", "text/html; charset=utf-8");
        return r;
    });

    // Inicio de sesión: correo + contraseña (la contraseña se guarda con hash SHA-256 y sal)
    CROW_ROUTE(app, "/api/login").methods("POST"_method)(
        [&](const crow::request& req) {
        auto b = crow::json::load(req.body);
        if (!b || !b.has("email") || !b.has("password"))
            return json_err(400, "Faltan el correo y la contraseña");
        std::string email = b["email"].s(), pass = b["password"].s();
        try {
            Tx tx(db);
            auto r = tx.query(
                "SELECT id, nombre, tipo FROM usuario "
                "WHERE LOWER(email) = LOWER(:e) "
                "AND password_hash = LOWER(RAWTOHEX(STANDARD_HASH(salt || :p, 'SHA256')))",
                {{"e", email}, {"p", pass}});
            if (r.empty()) return json_err(401, "Correo o contraseña incorrectos");
            Sesion s;
            s.id = std::stoll(r[0][0]); s.nombre = r[0][1]; s.tipo = r[0][2];
            s.expira = std::chrono::steady_clock::now() + DURACION_SESION;
            std::string tok = token_nuevo();
            { std::lock_guard<std::mutex> lk(g_mx); g_sesiones[tok] = s; }
            crow::json::wvalue out;
            out["nombre"] = s.nombre; out["tipo"] = s.tipo;
            crow::response res = json_ok(std::move(out));
            res.add_header("Set-Cookie", "sid=" + tok +
                           "; Path=/; HttpOnly; SameSite=Strict; Max-Age=7200");
            return res;
        } catch (std::exception& e) { return json_err(500, e.what()); }
    });

    CROW_ROUTE(app, "/api/logout").methods("POST"_method)(
        [&](const crow::request& req) {
        std::string t = cookie_sid(req);
        if (!t.empty()) { std::lock_guard<std::mutex> lk(g_mx); g_sesiones.erase(t); }
        crow::json::wvalue out; out["ok"] = true;
        crow::response res = json_ok(std::move(out));
        res.add_header("Set-Cookie", "sid=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
        return res;
    });

    // Quién soy (la página lo usa al cargar para saber si hay sesión)
    CROW_ROUTE(app, "/api/me")([&](const crow::request& req) {
        REQUIRE_LOGIN
        crow::json::wvalue out;
        out["id"] = ses.id; out["nombre"] = ses.nombre; out["tipo"] = ses.tipo;
        return json_ok(std::move(out));
    });

    // Catálogo: listar
    CROW_ROUTE(app, "/api/instrumentos")([&](const crow::request& req) {
        REQUIRE_LOGIN
        try {
            Tx tx(db);
            auto rows = tx.query(
                "SELECT id, nombre, categoria, ubicacion, requiere_tecnico, "
                "TO_CHAR(precio_hora,'FM99999990.00','NLS_NUMERIC_CHARACTERS=''.,'''), estado "
                "FROM instrumento ORDER BY nombre");
            crow::json::wvalue out = crow::json::wvalue::list();
            for (size_t i = 0; i < rows.size(); ++i) {
                out[i]["id"] = std::stoll(rows[i][0]);
                out[i]["nombre"] = rows[i][1];
                out[i]["categoria"] = rows[i][2];
                out[i]["ubicacion"] = rows[i][3];
                out[i]["requiere_tecnico"] = rows[i][4] == "1";
                out[i]["precio_hora"] = std::stod(rows[i][5]);
                out[i]["estado"] = rows[i][6];
            }
            return json_ok(std::move(out));
        } catch (std::exception& e) { return json_err(500, e.what()); }
    });

    // Catálogo: crear instrumento
    CROW_ROUTE(app, "/api/instrumentos").methods("POST"_method)(
        [&](const crow::request& req) {
        REQUIRE_ADMIN
        auto b = crow::json::load(req.body);
        if (!b || !b.has("nombre") || !b.has("categoria"))
            return json_err(400, "Faltan campos: nombre y categoria");
        std::string nombre = b["nombre"].s(), cat = b["categoria"].s();
        if (nombre.empty()) return json_err(400, "El nombre no puede estar vacío");
        if (!categoria_valida(cat)) return json_err(400, "Categoría no válida");
        std::string ubic = b.has("ubicacion") ? std::string(b["ubicacion"].s())
                                              : "Laboratorio Campus Rabanales";
        std::string tec = (b.has("requiere_tecnico") && b["requiere_tecnico"].b()) ? "1" : "0";
        std::string precio = "0";
        if (b.has("precio_hora")) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.2f", b["precio_hora"].d());  // siempre 2 decimales
            precio = buf;
        }
        try {
            Tx tx(db);
            std::string id = tx.query("SELECT seq_instrumento.NEXTVAL FROM dual")[0][0];
            tx.exec("INSERT INTO instrumento (id, nombre, categoria, ubicacion, requiere_tecnico, precio_hora) "
                    "VALUES (:id, :n, :c, :u, :t, TO_NUMBER(:p,'9999990.99','NLS_NUMERIC_CHARACTERS=''.,'''))",
                    {{"id", id}, {"n", nombre}, {"c", cat}, {"u", ubic}, {"t", tec}, {"p", precio}});
            tx.commit();
            crow::json::wvalue out; out["id"] = std::stoll(id);
            return json_ok(std::move(out), 201);
        } catch (std::exception& e) { return json_err(500, e.what()); }
    });

    // Cambiar estado: DISPONIBLE / RESERVADO / AVERIADO / MANTENIMIENTO
    CROW_ROUTE(app, "/api/instrumentos/<int>/estado").methods(crow::HTTPMethod::Patch)(
        [&](const crow::request& req, int id) {
        REQUIRE_ADMIN
        auto b = crow::json::load(req.body);
        if (!b || !b.has("estado")) return json_err(400, "Falta el campo estado");
        std::string estado = b["estado"].s();
        if (!estado_valido(estado)) return json_err(400, "Estado no válido");
        try {
            Tx tx(db);
            auto n = tx.exec("UPDATE instrumento SET estado = :e WHERE id = :i",
                             {{"e", estado}, {"i", std::to_string(id)}});
            if (n == 0) return json_err(404, "Instrumento no encontrado");
            tx.exec("INSERT INTO estado_historial (instrumento_id, estado_nuevo) VALUES (:i, :e)",
                    {{"i", std::to_string(id)}, {"e", estado}});
            tx.commit();
            crow::json::wvalue out; out["estado"] = estado;
            return json_ok(std::move(out));
        } catch (std::exception& e) { return json_err(500, e.what()); }
    });

    // Reservas: listar (opcionalmente por instrumento)
    CROW_ROUTE(app, "/api/reservas")([&](const crow::request& req) {
        REQUIRE_LOGIN
        try {
            Tx tx(db);
            std::string sql =
                "SELECT r.id, i.nombre, u.nombre, u.tipo, "
                "TO_CHAR(r.inicio,'YYYY-MM-DD HH24:MI'), TO_CHAR(r.fin,'YYYY-MM-DD HH24:MI'), r.estado, r.usuario_id "
                "FROM reserva r JOIN instrumento i ON i.id = r.instrumento_id "
                "JOIN usuario u ON u.id = r.usuario_id ";
            Binds b;
            if (req.url_params.get("instrumento")) {
                sql += "WHERE r.instrumento_id = :i ";
                b.push_back({"i", req.url_params.get("instrumento")});
            }
            sql += "ORDER BY r.inicio";
            auto rows = tx.query(sql, b);
            crow::json::wvalue out = crow::json::wvalue::list();
            for (size_t i = 0; i < rows.size(); ++i) {
                out[i]["id"] = std::stoll(rows[i][0]);
                out[i]["instrumento"] = rows[i][1];
                // Un usuario normal solo ve los nombres de sus propias reservas
                bool ver = (ses.tipo == "ADMIN") || (rows[i][7] == std::to_string(ses.id));
                out[i]["usuario"] = ver ? rows[i][2] : std::string("Ocupado");
                out[i]["tipo"] = ver ? rows[i][3] : std::string("");
                out[i]["inicio"] = rows[i][4];
                out[i]["fin"] = rows[i][5];
                out[i]["estado"] = rows[i][6];
            }
            return json_ok(std::move(out));
        } catch (std::exception& e) { return json_err(500, e.what()); }
    });

    // Reservas: crear (aplica la prioridad UCO)
    CROW_ROUTE(app, "/api/reservas").methods("POST"_method)(
        [&](const crow::request& req) {
        REQUIRE_LOGIN
        auto b = crow::json::load(req.body);
        if (!b || !b.has("instrumento_id") || !b.has("inicio") || !b.has("fin"))
            return json_err(400, "Faltan campos: instrumento_id, inicio, fin");
        try {
            auto r = crear_reserva(db,
                std::to_string(static_cast<long long>(b["instrumento_id"].i())),
                std::to_string(ses.id),
                b["inicio"].s(), b["fin"].s());
            if (r.http != 201) return json_err(r.http, r.mensaje);
            crow::json::wvalue out; out["id"] = r.id; out["mensaje"] = r.mensaje;
            return json_ok(std::move(out), 201);
        } catch (std::exception& e) { return json_err(500, e.what()); }
    });

    app.port(8080).multithreaded().run();
    return 0;
}

int main() {
    try {
        return run();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ERROR: %s\n", e.what());
        return 1;
    }
}
