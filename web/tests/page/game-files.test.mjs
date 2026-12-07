// The files of the folders of the games that the engine page takes (web/page/main.js), as the engine takes them:
// the archives of the game at the top of each folder, and the loose files the game reads.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';

// The rules are a block of main.js (the kit takes the page's files by their names): read from between its markers.
const page = readFileSync(new URL('../../page/main.js', import.meta.url), 'utf8');
const block = page.slice(page.indexOf('// ---- The files of the folders of the games ----'), page.indexOf('// ---- end of the files of the folders of the games ----'));
const { isGameArchive, isGameFile, isGameLoose } = new Function(`${block}\nreturn { isGameArchive, isGameFile, isGameLoose };`)();

test('the archives of Zero Hour, of Generals and of their languages are taken, in any case', () => {
  for (const name of ['INIZH.big', 'inizh.BIG', 'EnglishZH.big', 'AudioEnglishZH.big', 'SpeechGermanZH.big', 'W3DEnglishZH.big',
    'PatchINI.big', 'gensecZH.big', 'INI.big', 'maps.big', 'English.big', 'AudioEnglish.big', 'Music.big', 'MusicZH.big'])
    assert.equal(isGameArchive(name), true, name);
});

test('archives of mods in the game folder are not: Contra X\'s own, our merged ones, other mods\'', () => {
  // The live error of 4 Nov: a Community Patch game in a browser on Windows ended on Contra's ai_markers.ini.
  for (const name of ['!ContraXBeta2_INI.big', '!!ContraXBeta2_Patch1.big', 'contra-00.big', '!TEOD_INI.big', '_469_CWC.big',
    '!Shw_Textures.big', 'INIZH.big.mod', 'Contra009Final.ctr'])
    assert.equal(isGameArchive(name), false, name);
});

test('of the loose files, those the game ships and the maps; no INI, texts or windows of a mod', () => {
  for (const path of ['Data/Cursors/SCCAttack.ani', 'Data/WaterPlane/caust00.tga', 'Data/Movies/EA_LOGO.bik', 'Data/English/Movies/a.bik',
    'Data/Scripts/SkirmishScripts.scb', 'data/scripts/scripts.ini', 'Maps/My Map/My Map.map'])
    assert.equal(isGameLoose(path), true, path);
  for (const path of ['Data/INI/Object/ai_markers.ini', 'Data/INI/INIZH.big', 'Data/Generals.str', 'Data/English/generals.csf',
    'Window/ControlBar.wnd', 'Art/Textures/x.tga', 'Data/Scripts/Other.scb', 'CommandersOnlineData/Mods/contra/v/contra-00.big'])
    assert.equal(isGameLoose(path), false, path);
});

test('an archive is taken only at the top of a folder of the games', () => {
  assert.equal(isGameFile('INIZH.big'), true);
  assert.equal(isGameFile('Data/INI/INIZH.big'), false);
  assert.equal(isGameFile('CommandersOnlineData/Mods/contra/x/INIZH.big'), false);
  assert.equal(isGameFile('!ContraXBeta2_INI.big'), false);
});
