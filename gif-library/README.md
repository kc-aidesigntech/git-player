# GIF Library

Next.js App Router app that compresses uploaded GIFs to QT Py–safe specs (**≤240×240**, **≤1.5 MB**), stores them in Supabase, and lets anyone browse / download device-ready packs for an SD card.

Deployed as a **standalone Heroku app** from this `gif-library/` directory (not the monorepo root).

## Features

- Email/password auth via Supabase (`@supabase/ssr` cookie sessions)
- Auth-gated `/upload` with server-side **ffmpeg** compression
- Public catalog at `/` and detail at `/library/[id]`
- Single GIF download + **SD pack ZIP** of selected/all ready GIFs

## Local development

### Prerequisites

- Node.js 22.x
- [ffmpeg](https://ffmpeg.org/) on `PATH` (required at **runtime** for uploads; TypeScript build works without it)
- A Supabase project

### Setup

```bash
cd gif-library
cp .env.example .env.local
# fill in Supabase URL / anon key / service role / site URL
npm install
```

### Apply database + storage migrations

From `gif-library/` (after linking a project with `supabase link`):

```bash
supabase db push
```

Or paste `supabase/migrations/20261116021427_gifs_catalog_and_storage.sql` into the Supabase SQL editor.

Also add your site URL to **Authentication → URL configuration** (e.g. `http://localhost:3000` and the `/auth/callback` redirect).

### Run

```bash
npm run dev
```

Open [http://localhost:3000](http://localhost:3000).

If ffmpeg is missing, `/api/upload` returns a clear error — install ffmpeg to compress locally.

### Scripts

| Script | Purpose |
|--------|---------|
| `npm run dev` | Next.js dev server |
| `npm run build` | Production build |
| `npm start` | `next start -p ${PORT:-3000}` (Heroku uses `$PORT`) |

## Environment variables

| Variable | Public? | Purpose |
|----------|---------|---------|
| `NEXT_PUBLIC_SUPABASE_URL` | yes | Supabase project URL |
| `NEXT_PUBLIC_SUPABASE_ANON_KEY` | yes | Anon / publishable key |
| `SUPABASE_SERVICE_ROLE_KEY` | **no** | Service role (server-only; never `NEXT_PUBLIC_*`) |
| `NEXT_PUBLIC_SITE_URL` | yes | Canonical site origin for auth redirects |

## Heroku deploy

Heroku expects `package.json` at the **app root**. Deploy **this subdirectory** as the app root (not the parent `gif-player` repo).

### 1. Create the app from `gif-library/`

```bash
cd gif-library
heroku create your-gif-library-app
```

If the git remote is the monorepo root, use a subtree push or set the Heroku project to track only this folder (e.g. deploy from a branch that contains only `gif-library` contents, or `git subtree push --prefix gif-library heroku main`).

### 2. Buildpacks (order matters)

ffmpeg **first**, then Node:

```bash
heroku buildpacks:clear
heroku buildpacks:add --index 1 https://github.com/jonathanong/heroku-buildpack-ffmpeg-latest.git
heroku buildpacks:add --index 2 heroku/nodejs
```

### 3. Config vars

```bash
heroku config:set \
  NEXT_PUBLIC_SUPABASE_URL=https://YOUR_REF.supabase.co \
  NEXT_PUBLIC_SUPABASE_ANON_KEY=your_anon_key \
  SUPABASE_SERVICE_ROLE_KEY=your_service_role_key \
  NEXT_PUBLIC_SITE_URL=https://your-gif-library-app.herokuapp.com
```

Add the Heroku URL to Supabase Auth redirect allow-list (`…/auth/callback`).

### 4. Deploy & scale

```bash
git push heroku main
heroku ps:scale web=1
heroku open
```

`Procfile` runs `web: npm start`, which binds `next start` to `$PORT`.

## Encoder contract

Matches the QT Py sketch limits:

1. Validate real GIF magic (`GIF87a` / `GIF89a`)
2. ffmpeg scale longest side to 240, regenerate optimize; optionally lower fps
3. Reject if still **> 1 536 KB**
4. Upload to Storage bucket `device-gifs` under `{user_id}/{uuid}.gif` and insert a `gifs` catalog row

## Project layout

```
gif-library/
  Procfile
  src/app/           # App Router pages + API routes
  src/lib/compress.ts
  src/lib/supabase/  # browser / server / proxy clients
  supabase/migrations/
```
