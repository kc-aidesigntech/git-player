-- GIF Library catalog + device-gifs storage bucket
-- Apply with: supabase db push  (from gif-library/) or paste into SQL editor

create extension if not exists "pgcrypto";

create table if not exists public.gifs (
  id uuid primary key default gen_random_uuid(),
  owner_id uuid not null references auth.users (id) on delete cascade,
  title text not null,
  slug text not null unique,
  original_name text not null,
  width integer not null check (width > 0),
  height integer not null check (height > 0),
  byte_size integer not null check (byte_size > 0),
  storage_path text not null,
  status text not null check (status in ('ready', 'failed')),
  created_at timestamptz not null default now()
);

create index if not exists gifs_status_created_at_idx
  on public.gifs (status, created_at desc);

create index if not exists gifs_owner_id_idx
  on public.gifs (owner_id);

alter table public.gifs enable row level security;

create policy "Public can read ready gifs"
  on public.gifs
  for select
  to anon, authenticated
  using (status = 'ready');

create policy "Owners can insert own gifs"
  on public.gifs
  for insert
  to authenticated
  with check (auth.uid() = owner_id);

create policy "Owners can update own gifs"
  on public.gifs
  for update
  to authenticated
  using (auth.uid() = owner_id)
  with check (auth.uid() = owner_id);

create policy "Owners can delete own gifs"
  on public.gifs
  for delete
  to authenticated
  using (auth.uid() = owner_id);

insert into storage.buckets (id, name, public, file_size_limit, allowed_mime_types)
values (
  'device-gifs',
  'device-gifs',
  true,
  1572864,
  array['image/gif']
)
on conflict (id) do update
set
  public = excluded.public,
  file_size_limit = excluded.file_size_limit,
  allowed_mime_types = excluded.allowed_mime_types;

create policy "Public read device-gifs"
  on storage.objects
  for select
  to anon, authenticated
  using (bucket_id = 'device-gifs');

create policy "Authenticated upload own device-gifs"
  on storage.objects
  for insert
  to authenticated
  with check (
    bucket_id = 'device-gifs'
    and (storage.foldername(name))[1] = auth.uid()::text
  );

create policy "Authenticated update own device-gifs"
  on storage.objects
  for update
  to authenticated
  using (
    bucket_id = 'device-gifs'
    and (storage.foldername(name))[1] = auth.uid()::text
  )
  with check (
    bucket_id = 'device-gifs'
    and (storage.foldername(name))[1] = auth.uid()::text
  );

create policy "Authenticated delete own device-gifs"
  on storage.objects
  for delete
  to authenticated
  using (
    bucket_id = 'device-gifs'
    and (storage.foldername(name))[1] = auth.uid()::text
  );
