"""Merge reviewed translations and build per-game Russian PK3s in build/.
No deployment: originals in OE_Release are not changed by this script.
"""
import json,re,zipfile,collections
from pathlib import Path
root=Path(__file__).resolve().parents[1]
release=Path('C:/Experements/OE_Release')
work=root/'localization-work'
for game in ['oe','oe2']:
 source=json.loads((release/game/'localization/en-US.lang').read_text(encoding='utf8'))
 if game=='oe':result=json.loads((work/game/'ru-RU.lang').read_text(encoding='utf8'))
 else:
  result=json.loads(json.dumps(source))
  for f in sorted((work/game).glob('part-*.json')):
   for k,v in json.loads(f.read_text(encoding='utf8')).items():
    result['strings' if k in source['strings'] else 'modCandidates'][k]=v
 rtx_ui=json.loads((work/'oe2'/'ui-rtx-strings.json').read_text(encoding='utf8'))
 result['strings'].update(rtx_ui if game=='oe2' else {
  k:v for k,v in rtx_ui.items() if k.startswith(('ui.video.', 'ui.dlss.'))
 })
 result['language']='ru-RU';result['glyphEncoding']='ru-atlas-v1'
 result['strings'].update({'ui.language':'Язык','ui.back':'Назад','ui.original':'Оригинал','ui.english':'English','ui.russian':'Русский'})
 issues=[];unchanged=[]
 for group in ['strings','modCandidates']:
  assert source[group].keys()<=result[group].keys()
  for key,old in source[group].items():
   new=result[group][key]
   if new==old and re.search('[A-Za-z]',old):unchanged.append(key)
   tokens=r'%[1-9]' if game=='oe2' and key.startswith('strings.') else r'%(?:[-+ #0]*\d*(?:\.\d+)?[hl]*[diuoxXfFeEgGcs%])'
   if re.findall(tokens,old)!=re.findall(tokens,new):issues.append((key,'placeholders'))
   if collections.Counter(c for c in old if 127<=ord(c)<=255)!=collections.Counter(c for c in new if 127<=ord(c)<=255):issues.append((key,'icon bytes'))
   if any(ord(c)>255 and not ('А'<=c<='я' or c in 'Ёё') for c in new):issues.append((key,'unsupported Unicode'))
   if old.count('|')!=new.count('|'):issues.append((key,'line separators'))
 out=work/game/'ru-RU.lang'
 # OE1 output is owned by translator until finished: don't overwrite it here.
 if game=='oe2':out.write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
 (work/game/'validation.json').write_text(json.dumps({'issues':issues,'unchanged':unchanged},indent=2),encoding='utf8')
 if issues:
  print(game,'BLOCKED',len(issues),issues[:12]);continue
 target=root/'build'/game/'ru-RU.localization.pk3'
 with zipfile.ZipFile(target,'w',zipfile.ZIP_DEFLATED) as z:
  # QVM's q3lcc byte handling rejects raw UTF-8. JSON escapes preserve the
  # Cyrillic text while keeping the packed .lang strictly ASCII.
  z.writestr('localization/ru-RU.lang',json.dumps(result,ensure_ascii=True,indent=2)+'\n')
  z.writestr('localization/overrides.txt','font.bmp=ui/font.png\nlarger_font.bmp=ui/larger_font.png\n' if game=='oe' else 'Font.bmp=ui/Font.png\nFont_LG.bmp=ui/Font_LG.png\n')
  for f in sorted((work/game/'ui').glob('*.png')):z.write(f,'ui/'+f.name)
 with zipfile.ZipFile(target) as z:assert z.testzip() is None
 print(game,'built',target,'unchanged entries',len(unchanged))
