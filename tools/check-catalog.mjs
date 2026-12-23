// Verifica el catálogo de shaders (data/shaders.json, la fuente de verdad).
// Checks the shader catalog (data/shaders.json, the single source of truth).
//
// Uso / usage:
//   node tools/check-catalog.mjs <shaders.json>                          valida el catálogo
//   node tools/check-catalog.mjs <shaders.json> --repo <nombre> --dir .  además compara con un pack
//
// Con --repo, cada .shader del pack debe estar en el catálogo bajo ese repo, y cada archivo
// que el catálogo asigna a ese repo debe existir. Los .shader que no deben aparecer en el
// dock se listan, uno por línea, en .catalog-ignore en la raíz del pack.
// With --repo, every .shader in the pack must be listed under that repo, and every file the
// catalog assigns to that repo must exist. Shaders that must not appear in the dock go in
// .catalog-ignore (one per line) at the pack root.
import { readFileSync, readdirSync, existsSync, statSync } from 'node:fs';
import { join, basename } from 'node:path';

const args = process.argv.slice(2);
const src = args[0];
const opt = (name) => { const i = args.indexOf(name); return i > 0 ? args[i + 1] : undefined; };
// Los packs se renombraron de obs-* a schnusky-* en GitHub, pero en el catálogo "repo" sigue con
// el nombre viejo: es parte de la clave con la que el dock mezcla el catálogo incluido y el
// descargado, y cambiarlo duplicaría las entradas en los docks ya instalados.
// Packs were renamed from obs-* to schnusky-* on GitHub; the catalog keeps the old "repo" name
// because the dock keys entries by it, and changing it would duplicate them in installed docks.
const RENAMED = {
  'schnusky-kr36': 'obs-kr36',
  'schnusky-liquid-glass': 'obs-liquid-glass',
  'schnusky-loving-spies': 'obs-loving-spies',
  'schnusky-modern-tv': 'obs-modern-tv',
  'schnusky-retro-tv': 'obs-retro-tv',
  'schnusky-shader-dock': 'obs-shader-dock',
};
const repoArg = opt('--repo');
const repo = RENAMED[repoArg] ?? repoArg;
const dir = opt('--dir') || '.';
if (!src) { console.error('Uso: node tools/check-catalog.mjs <shaders.json> [--repo <nombre> --dir <ruta>]'); process.exit(2); }

const errors = [];
const err = (m) => errors.push(m);

let list;
try { list = JSON.parse(readFileSync(src, 'utf8')); } catch (e) { console.error(`No se pudo leer ${src}: ${e.message}`); process.exit(2); }
if (!Array.isArray(list)) { console.error(`${src} debe ser una lista JSON`); process.exit(2); }

// 1. Estructura del catálogo / catalog structure
const TYPES = new Set(['sequence', 'continuous', 'stinger', 'corners', 'notch']);
const KEYS = new Set(['repo', 'label', 'label_en', 'type', 'duration', 'files', 'kinds', 'packs', 'power']);
const isStrList = (v) => Array.isArray(v) && v.every((x) => typeof x === 'string' && x);
const owner = new Map(); // archivo → repo
list.forEach((e, i) => {
  const at = `entrada ${i + 1} (${e?.label ?? '?'})`;
  if (!e || typeof e !== 'object' || Array.isArray(e)) { err(`entrada ${i + 1}: no es un objeto`); return; }
  for (const k of Object.keys(e)) if (!KEYS.has(k)) err(`${at}: campo desconocido "${k}"`);
  if (!e.repo || typeof e.repo !== 'string') err(`${at}: falta "repo"`);
  if (!e.label || typeof e.label !== 'string') err(`${at}: falta "label"`);
  if (e.label_en !== undefined && (typeof e.label_en !== 'string' || !e.label_en)) err(`${at}: "label_en" debe ser texto`);
  if (!TYPES.has(e.type)) err(`${at}: "type" inválido: ${e.type}`);
  if (e.duration !== undefined && !(typeof e.duration === 'number' && e.duration > 0)) err(`${at}: "duration" debe ser un número > 0`);
  if (e.type === 'sequence' && e.duration === undefined) err(`${at}: una "sequence" necesita "duration"`);
  if (e.files !== undefined && !isStrList(e.files)) err(`${at}: "files" debe ser una lista de nombres`);
  if (e.kinds !== undefined && !isStrList(e.kinds)) err(`${at}: "kinds" debe ser una lista de tipos de filtro o fuente`);
  if (e.packs !== undefined && (!isStrList(e.packs) || e.kinds === undefined)) err(`${at}: "packs" debe ser una lista de packs, junto con "kinds"`);
  if (e.power !== undefined && (typeof e.power !== 'string' || !e.power || e.kinds === undefined)) err(`${at}: "power" debe ser el nombre de un ajuste del filtro, junto con "kinds"`);
  const files = isStrList(e.files) ? e.files : [], kinds = isStrList(e.kinds) ? e.kinds : [];
  if (!files.length && !kinds.length) err(`${at}: necesita "files" o "kinds"`);
  for (const f of files) {
    if (!f.endsWith('.shader') || /[\\/]/.test(f)) err(`${at}: nombre de archivo inválido: ${f}`);
    if (owner.has(f)) err(`${at}: ${f} ya aparece en otra entrada (${owner.get(f)})`);
    owner.set(f, e.repo);
  }
});

// 2. Comparación con un pack / compare with a pack
if (repo) {
  const walk = (d) => readdirSync(d).flatMap((n) => {
    if (n === '.git' || n === 'node_modules' || n.startsWith('.catalog')) return [];
    const p = join(d, n);
    return statSync(p).isDirectory() ? walk(p) : [p];
  });
  const present = new Set(walk(dir).filter((p) => p.endsWith('.shader')).map((p) => basename(p)));
  const ignoreFile = join(dir, '.catalog-ignore');
  const ignored = new Set(existsSync(ignoreFile)
    ? readFileSync(ignoreFile, 'utf8').split(/\r?\n/).map((l) => l.trim()).filter((l) => l && !l.startsWith('#'))
    : []);

  for (const f of present) {
    if (ignored.has(f)) continue;
    if (!owner.has(f)) err(`${f} no está en el catálogo (agrégalo a shader-dock/data/shaders.json o a .catalog-ignore)`);
    else if (owner.get(f) !== repo) err(`${f} está en el catálogo bajo "${owner.get(f)}", no bajo "${repo}"`);
  }
  for (const [f, r] of owner) {
    if (r === repo && !present.has(f)) err(`el catálogo lista ${f} en ${repo}, pero el archivo no existe`);
  }
  console.log(`${repo}: ${present.size} shaders, ${ignored.size} ignorados`);
}

if (errors.length) {
  for (const m of errors) console.log(`::error::${m}`);
  process.exit(1);
}
console.log(`Catálogo correcto: ${list.length} entradas`);
