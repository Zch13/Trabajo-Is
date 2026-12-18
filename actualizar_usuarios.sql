-- Para quien YA ejecutó la versión anterior de schema.sql.
-- Añade contraseñas a la tabla de usuarios y deja las cuentas de prueba.
-- Ejecutar con el usuario sgcict (F5 en SQL Developer). No borra instrumentos ni reservas.

ALTER TABLE usuario ADD (salt VARCHAR2(16), password_hash VARCHAR2(64));

UPDATE usuario SET salt = DBMS_RANDOM.STRING('X', 16);

UPDATE usuario SET password_hash = LOWER(RAWTOHEX(STANDARD_HASH(
  salt || CASE email
            WHEN 'admin@uco.es'           THEN 'admin123'
            WHEN 'ana@uco.es'             THEN 'uco123'
            WHEN 'contacto@externa.com'   THEN 'externo123'
            ELSE 'tecnico123'
          END, 'SHA256')));

ALTER TABLE usuario MODIFY (salt NOT NULL, password_hash NOT NULL);
COMMIT;

-- Cuentas resultantes:
--   admin@uco.es            / admin123    (ADMIN)
--   ana@uco.es              / uco123      (UCO)
--   contacto@externa.com    / externo123  (EXTERNO)
--   tecnico@uco.es          / tecnico123  (CICT)

-- Comprobación:
-- SELECT id, nombre, email, tipo FROM usuario;
