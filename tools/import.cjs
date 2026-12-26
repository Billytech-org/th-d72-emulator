#!/usr/bin/env node
// Make the firmware image from YOUR updater, for the native emulator and the tests:  node tools/import.cjs UPDATER.zip local/v107.bin
const fs=require('fs'),FW=require('../web/firmware.js');
const [i,o]=process.argv.slice(2); if(!i||!o){ console.error('usage: node tools/import.cjs UPDATER(.zip|.exe) OUT.bin'); process.exit(2); }
FW.importUpdater(fs.readFileSync(i)).then(r=>{ fs.writeFileSync(o,r.image); console.log(`${r.model} V${r.version} ${r.kind}${r.tested?'':' (untested)'} crc ${r.crc.toString(16)} -> ${o}`); console.log(r.note); },e=>{ console.error('refused:',e.message); process.exit(1); });
