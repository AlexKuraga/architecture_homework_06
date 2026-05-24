CREATE EXTENSION IF NOT EXISTS pgcrypto;

CREATE TABLE users (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    login TEXT NOT NULL UNIQUE,
    password_salt TEXT NOT NULL,
    password_hash TEXT NOT NULL,
    first_name TEXT NOT NULL,
    last_name TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE sessions (
    token TEXT PRIMARY KEY,
    user_id UUID NOT NULL
        REFERENCES users(id)
        ON DELETE CASCADE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE folders (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    name TEXT NOT NULL CHECK (name NOT LIKE '%/%'),

    parent_folder_id UUID
        REFERENCES folders(id)
        ON DELETE RESTRICT,

    owner_user_id UUID NOT NULL
        REFERENCES users(id)
        ON DELETE CASCADE,

    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    UNIQUE(owner_user_id, parent_folder_id, name)
);

CREATE TABLE files (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),

    folder_id UUID NOT NULL
        REFERENCES folders(id)
        ON DELETE RESTRICT,

    name TEXT NOT NULL CHECK (name NOT LIKE '%/%'),
    media_type TEXT NOT NULL,
    content_base64 TEXT NOT NULL,

    size_bytes BIGINT NOT NULL CHECK (size_bytes BETWEEN 0 AND 10737418240),

    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    UNIQUE(folder_id, name)
);

CREATE INDEX idx_folders_owner
ON folders(owner_user_id);

CREATE INDEX idx_folders_parent
ON folders(parent_folder_id);

CREATE INDEX idx_files_folder
ON files(folder_id);

CREATE INDEX idx_files_folder_name
ON files(folder_id, name);

CREATE INDEX idx_users_first_name_prefix
ON users (LOWER(first_name) text_pattern_ops);

CREATE INDEX idx_users_last_name_prefix
ON users (LOWER(last_name) text_pattern_ops);