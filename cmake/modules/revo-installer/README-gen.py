import base64
S='/tmp/claude-0/nsis'; F='/home/claude/revotech-sites/public/fonts'
L='/home/claude/revotech-sites/content/revo3d-pl/static/book/app/img/revo_logo.svg'; IMG='/home/claude/revo-content/grafiki/revon-belt-350x350x300-przezroczyste.png'
b=lambda p:base64.b64encode(open(p,'rb').read()).decode()
logo=open(L).read().replace('width="440" height="132"','width="150" height="45"')
css=f'''@font-face{{font-family:B;src:url(data:font/woff2;base64,{b(F+'/barlow-semi-condensed-latin-ext-600-normal.woff2')});unicode-range:U+0100-024F}}
@font-face{{font-family:B;src:url(data:font/woff2;base64,{b(F+'/barlow-semi-condensed-latin-600-normal.woff2')})}}
@font-face{{font-family:I;src:url(data:font/woff2;base64,{b(F+'/inter-latin-ext-400-normal.woff2')});unicode-range:U+0100-024F}}
@font-face{{font-family:I;src:url(data:font/woff2;base64,{b(F+'/inter-latin-400-normal.woff2')})}}
*{{margin:0}}body{{font:13px I,sans-serif;background:#000}}
.w{{width:640px;height:400px;background:#0E0F11;color:#F2F3F5;position:relative;overflow:hidden}}
.glow{{position:absolute;right:-120px;top:-80px;width:520px;height:520px;background:radial-gradient(circle,#1d4fa855,transparent 65%)}}
.logo{{position:absolute;left:36px;top:36px}}
.k{{position:absolute;left:38px;top:92px;font:600 12px B;letter-spacing:.4em;color:#3d8bff}}
.h{{position:absolute;left:36px;top:126px;font:600 30px/1.08 B;letter-spacing:.02em;width:330px}}
.s{{position:absolute;left:38px;top:204px;color:#9aa1a9;width:270px;line-height:1.5}}
.m{{position:absolute;right:-10px;top:70px;width:330px}}
.bar{{position:absolute;left:0;right:0;bottom:0;height:84px;background:#16181b;border-top:1px solid #22262b}}
.pl{{position:absolute;left:36px;top:15px;color:#6E747C;font-size:11px}}
.btn{{width:124px;height:40px;background:#3d8bff;color:#fff;font:600 15px/40px B;letter-spacing:.2em;text-align:center;border-radius:4px}}
.chk{{width:16px;height:16px;border-radius:3px;background:#3d8bff;color:#fff;font:11px/16px sans-serif;text-align:center}}
.chk.off{{background:#0E0F11;border:1px solid #4a525c;width:14px;height:14px}}'''
top=f'<div class=glow></div><div class=logo>{logo}</div><div class=k>SLICER</div><img class=m src="data:image/png;base64,{b(IMG)}">'
P={'start':top+'<div class=h>Czasem ewolucja.<br>Czasem <span style="color:#3d8bff">[r]</span>ewolucja.</div><div class=s>Darmowy slicer Revotech na bazie Orca Slicer. Działa z każdą drukarką z Klipperem, a z drukarkami Revon od razu.</div><div class=bar><div class=pl>Folder instalacji</div></div>',
'install':top+'<div class=h>Instaluję…</div><div class=s>Kopiuję pliki i profile maszyn Revon. To potrwa około minuty.</div><div class=bar></div>',
'done':top+'<div class=h>Gotowe</div><div class=s>[r]evo Slicer jest zainstalowany. Skrót znajdziesz na pulpicie i w menu Start.</div><div class=bar></div>'}
for k,v in P.items(): open(f'{S}/img/{k}.html','w').write(f'<!doctype html><meta charset=utf-8><style>{css}</style><div class=w>{v}</div>')
for k,v in {'btn_install':'<div class=btn>INSTALUJ</div>','btn_finish':'<div class=btn>ZAKOŃCZ</div>','chk_on':'<div style="padding:1px"><div class=chk>✓</div></div>','chk_off':'<div style="padding:1px"><div class="chk off"></div></div>'}.items():
  open(f'{S}/img/{k}.html','w').write(f'<!doctype html><meta charset=utf-8><style>{css}body{{background:#16181b}}</style>{v}')
