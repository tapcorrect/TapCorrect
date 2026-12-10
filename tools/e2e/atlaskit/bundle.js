// Bundles entry.js into one classic script plus its CSS (called by build.ps1
// with the output folder). Through esbuild's API rather than its command
// line, so no shell can mangle the quoted values.
const path = require('path');
const esbuild = require('esbuild');

const out = process.argv[2];
esbuild.build({
  entryPoints: [path.join(__dirname, 'entry.js')],
  bundle: true,
  format: 'iife',
  minify: true,
  // ASCII output: the page loads the file from disk, where a browser may
  // guess the wrong encoding.
  charset: 'ascii',
  logLevel: 'error',
  // The little of Node's "process" the editor's dependencies look at.
  banner: { js: "var process={env:{NODE_ENV:'production'},browser:true,nextTick:function(f){Promise.resolve().then(f);}};" },
  alias: { '@atlassian/relay-traceid': path.join(__dirname, 'relay-stub') },
  define: { 'process.env.NODE_ENV': '"production"', global: 'window' },
  loader: { '.woff': 'dataurl', '.woff2': 'dataurl', '.png': 'dataurl', '.svg': 'dataurl' },
  outfile: path.join(out, 'atlaskit.js'),
}).catch(() => process.exit(1));
