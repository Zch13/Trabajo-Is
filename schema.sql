-- SGCICT - Esquema Oracle (12c o superior)
-- Para una instalación NUEVA. Si ya tenías las tablas creadas, usa actualizar_usuarios.sql

CREATE SEQUENCE seq_usuario     START WITH 1 INCREMENT BY 1;
CREATE SEQUENCE seq_instrumento START WITH 1 INCREMENT BY 1;
CREATE SEQUENCE seq_reserva     START WITH 1 INCREMENT BY 1;

CREATE TABLE usuario (
  id            NUMBER PRIMARY KEY,
  nombre        VARCHAR2(120) NOT NULL,
  email         VARCHAR2(160) NOT NULL UNIQUE,
  tipo          VARCHAR2(10)  NOT NULL
                CHECK (tipo IN ('ADMIN','UCO','EXTERNO','CICT','CONTABLE')),
  salt          VARCHAR2(16)  NOT NULL,
  password_hash VARCHAR2(64)  NOT NULL   -- SHA-256(salt || contraseña), nunca la contraseña en claro
);

CREATE TABLE instrumento (
  id          NUMBER PRIMARY KEY,
  nombre      VARCHAR2(120) NOT NULL,
  categoria   VARCHAR2(30)  NOT NULL
              CHECK (categoria IN ('ESPECTROMETRO','MICROSCOPIO_ELECTRONICO',
                                   'DIFRACTOMETRO_RX','CROMATOGRAFO')),
  ubicacion   VARCHAR2(160) DEFAULT 'Laboratorio Campus Rabanales' NOT NULL,
  requiere_tecnico NUMBER(1) DEFAULT 0 NOT NULL,
  precio_hora NUMBER(10,2)  DEFAULT 0 NOT NULL,
  estado      VARCHAR2(15)  DEFAULT 'DISPONIBLE' NOT NULL
              CHECK (estado IN ('DISPONIBLE','RESERVADO','AVERIADO','MANTENIMIENTO'))
);

CREATE TABLE reserva (
  id             NUMBER PRIMARY KEY,
  instrumento_id NUMBER NOT NULL REFERENCES instrumento(id),
  usuario_id     NUMBER NOT NULL REFERENCES usuario(id),
  inicio         TIMESTAMP NOT NULL,
  fin            TIMESTAMP NOT NULL,
  creada_en      TIMESTAMP DEFAULT SYSTIMESTAMP NOT NULL,
  estado         VARCHAR2(12) DEFAULT 'CONFIRMADA' NOT NULL
                 CHECK (estado IN ('CONFIRMADA','DESPLAZADA','CANCELADA')),
  CONSTRAINT ck_reserva_horas CHECK (fin > inicio)
);
CREATE INDEX ix_reserva_instr ON reserva(instrumento_id, inicio, fin);

CREATE TABLE estado_historial (
  id             NUMBER GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
  instrumento_id NUMBER NOT NULL REFERENCES instrumento(id),
  estado_nuevo   VARCHAR2(15) NOT NULL,
  cambiado_en    TIMESTAMP DEFAULT SYSTIMESTAMP NOT NULL
);

-- Cuentas de prueba (contraseñas de demostración: cambiarlas en un uso real)
--   admin@uco.es            / admin123    -> ADMIN   (gestiona catálogo y estados)
--   ana@uco.es              / uco123      -> UCO     (investigadora, reserva)
--   contacto@externa.com    / externo123  -> EXTERNO (empresa, reserva)
INSERT INTO usuario (id, nombre, email, tipo, salt, password_hash) VALUES
  (seq_usuario.NEXTVAL, 'Administrador', 'admin@uco.es', 'ADMIN', 'saladmin0000001',
   LOWER(RAWTOHEX(STANDARD_HASH('saladmin0000001' || 'admin123', 'SHA256'))));
INSERT INTO usuario (id, nombre, email, tipo, salt, password_hash) VALUES
  (seq_usuario.NEXTVAL, 'Ana Investigadora UCO', 'ana@uco.es', 'UCO', 'salana00000002',
   LOWER(RAWTOHEX(STANDARD_HASH('salana00000002' || 'uco123', 'SHA256'))));
INSERT INTO usuario (id, nombre, email, tipo, salt, password_hash) VALUES
  (seq_usuario.NEXTVAL, 'Empresa Externa S.L.', 'contacto@externa.com', 'EXTERNO', 'salext00000003',
   LOWER(RAWTOHEX(STANDARD_HASH('salext00000003' || 'externo123', 'SHA256'))));

-- Instrumentos de prueba
INSERT INTO instrumento (id,nombre,categoria,requiere_tecnico,precio_hora)
  VALUES (seq_instrumento.NEXTVAL,'Microscopio electrónico SEM-01','MICROSCOPIO_ELECTRONICO',1,45);
INSERT INTO instrumento (id,nombre,categoria,requiere_tecnico,precio_hora)
  VALUES (seq_instrumento.NEXTVAL,'Difractómetro RX D8','DIFRACTOMETRO_RX',1,60);
COMMIT;
