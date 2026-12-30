// Genera el shaders.js del dock HTML (obs-shader-dock) a partir de data/shaders.json, la
// fuente de verdad del catálogo. El dock HTML se abre como file:// y no puede leer JSON con
// fetch, por eso necesita el catálogo como script.
// Builds obs-shader-dock's shaders.js from data/shaders.json (the catalog's source of truth).
// The HTML dock runs from file:// and can't fetch JSON, so it needs the catalog as a script.
//
// Uso / usage: node tools/shaders-js.mjs <shaders.json> <shaders.js>
import { readFileSync, writeFileSync } from 'node:fs';

const [src, out] = process.argv.slice(2);
if (!src || !out) { console.error('Uso: node tools/shaders-js.mjs <shaders.json> <shaders.js>'); process.exit(2); }
const list = JSON.parse(readFileSync(src, 'utf8'));
if (!Array.isArray(list)) { console.error(`${src} debe ser una lista JSON`); process.exit(2); }

const str = (s) => `'${String(s).replace(/\\/g, '\\\\').replace(/'/g, "\\'")}'`;
const val = (v) => Array.isArray(v) ? `[${v.map(str).join(', ')}]` : typeof v === 'number' ? String(v) : str(v);
const ORDER = ['repo', 'label', 'label_en', 'type', 'duration', 'files', 'kinds', 'packs'];

const HEADER = `// GENERADO desde shader-dock/data/shaders.json con tools/shaders-js.mjs: no lo edites aquí.
// GENERATED from shader-dock/data/shaders.json by tools/shaders-js.mjs: do not edit here.
// https://github.com/hjmeneses/shader-dock/blob/main/data/shaders.json
//
// Shaders propios que reconoce el dock, por nombre de archivo (sin importar la carpeta).
// Own shaders the dock recognizes, by file name (whatever the folder).
//
//   sequence    tiene Progreso y Bucle: el dock da Iniciar / Principio / Final y una barra
//               has Progress and Loop: the dock shows Play / Start / End and a progress bar
//   continuous  corre solo: el dock da encender / apagar  ·  runs on its own: on / off switch
//   stinger     transición: el dock no lo muestra  ·  transition: not listed
//   notch       notch / isla con estados y resortes: los estados y los atajos solo están en Shader Dock (plugin)
//               notch / island with states and springs: states and hotkeys are only in Shader Dock (plugin)
//   corners     esquinas tl/tr/br/bl: el dock da un pad con anclas para arrastrar
//               tl/tr/br/bl corners: the dock shows a pad with draggable anchors
//
// "files" incluye la versión en español y la de la carpeta en/. "duration" es el valor por
// defecto del shader, por si el filtro no lo tiene guardado en sus ajustes.
// "kinds" reconoce filtros nativos (plugins) por su tipo de filtro, en lugar de un archivo;
// deben usar los mismos ajustes: progress (0..100), auto_play y duration.
// "packs" distingue los efectos de un mismo filtro por su ajuste "pack"; la entrada sin packs es
// la de reserva.
// "packs" tells apart the effects of one filter by its "pack" setting; the entry without packs is
// the fallback.
`;

let body = '';
let prev;
for (const e of list) {
  if (prev !== undefined && e.repo !== prev) body += '\n';
  prev = e.repo;
  const parts = ORDER.filter((k) => e[k] !== undefined).map((k) => `${k}: ${val(e[k])}`);
  body += `  { ${parts.join(', ')} },\n`;
}
writeFileSync(out, `${HEADER}window.SHADER_MANIFEST = [\n${body}];\n`);
console.log(`${list.length} entradas → ${out}`);
