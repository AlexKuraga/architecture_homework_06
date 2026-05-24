-- USERS

INSERT INTO users (
    login,
    password_salt,
    password_hash,
    first_name,
    last_name
)
VALUES
('alice123', 'salt1', 'hash1', 'Alice', 'Ivanova'),
('bob99', 'salt2', 'hash2', 'Bob', 'Petrov'),
('carol', 'salt3', 'hash3', 'Carol', 'Sidorova'),
('dmitry', 'salt4', 'hash4', 'Dmitry', 'Kuznetsov'),
('elena', 'salt5', 'hash5', 'Elena', 'Smirnova'),
('fedor', 'salt6', 'hash6', 'Fedor', 'Orlov'),
('grigory', 'salt7', 'hash7', 'Grigory', 'Frolov'),
('helga', 'salt8', 'hash8', 'Helga', 'Mikhailova'),
('ivan', 'salt9', 'hash9', 'Ivan', 'Petrov'),
('julia', 'salt10', 'hash10', 'Julia', 'Romanova');

-- SESSIONS

INSERT INTO sessions (
    token,
    user_id
)
VALUES
(
    'token_alice',
    (SELECT id FROM users WHERE login = 'alice123')
),
(
    'token_bob',
    (SELECT id FROM users WHERE login = 'bob99')
);

-- FOLDERS

INSERT INTO folders (
    name,
    parent_folder_id,
    owner_user_id
)
VALUES
(
    'docs',
    NULL,
    (SELECT id FROM users WHERE login='alice123')
),
(
    'reports',
    (
        SELECT id
        FROM folders
        WHERE name='docs'
          AND owner_user_id=(
              SELECT id FROM users WHERE login='alice123'
          )
    ),
    (SELECT id FROM users WHERE login='alice123')
),
(
    'photos',
    NULL,
    (SELECT id FROM users WHERE login='alice123')
),
(
    'projects',
    NULL,
    (SELECT id FROM users WHERE login='bob99')
),
(
    'music',
    NULL,
    (SELECT id FROM users WHERE login='bob99')
),
(
    'work',
    NULL,
    (SELECT id FROM users WHERE login='carol')
),
(
    'pics',
    NULL,
    (SELECT id FROM users WHERE login='dmitry')
),
(
    'archives',
    NULL,
    (SELECT id FROM users WHERE login='dmitry')
),
(
    'backup',
    NULL,
    (SELECT id FROM users WHERE login='elena')
),
(
    'tests',
    NULL,
    (SELECT id FROM users WHERE login='grigory')
);

-- FILES

INSERT INTO files (
    folder_id,
    name,
    media_type,
    content_base64,
    size_bytes
)
VALUES
(
    (
        SELECT id
        FROM folders
        WHERE name='docs'
    ),
    'report.txt',
    'text/plain',
    'SGVsbG8=',
    5
),
(
    (
        SELECT id
        FROM folders
        WHERE name='photos'
    ),
    'image.png',
    'image/png',
    'aW1hZ2U=',
    5
),
(
    (
        SELECT id
        FROM folders
        WHERE name='music'
    ),
    'song.mp3',
    'audio/mpeg',
    'bXVzaWM=',
    5
),
(
    (
        SELECT id
        FROM folders
        WHERE name='work'
    ),
    'budget.xlsx',
    'application/vnd.ms-excel',
    'ZXhjZWw=',
    5
),
(
    (
        SELECT id
        FROM folders
        WHERE name='archives'
    ),
    'data.zip',
    'application/zip',
    'emlw',
    3
),
(
    (
        SELECT id
        FROM folders
        WHERE name='tests'
    ),
    'hello.txt',
    'text/plain',
    'SGVsbG8gd29ybGQ=',
    11
),
(
    (
        SELECT id
        FROM folders
        WHERE name='projects'
    ),
    'main.cpp',
    'text/plain',
    'Y29kZQ==',
    4
),
(
    (
        SELECT id
        FROM folders
        WHERE name='backup'
    ),
    'backup.sql',
    'application/sql',
    'YmFja3Vw',
    6
),
(
    (
        SELECT id
        FROM folders
        WHERE name='pics'
    ),
    'cat.jpg',
    'image/jpeg',
    'Y2F0',
    3
),
(
    (
        SELECT id
        FROM folders
        WHERE name='reports'
    ),
    'q1.pdf',
    'application/pdf',
    'cGRm',
    3
);