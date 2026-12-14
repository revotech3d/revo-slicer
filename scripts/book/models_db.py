#!/usr/bin/env python3
"""Writes resources/revo_models/models.json: every sample model with its preset, descriptions and what its picture shows."""
import json,re,os,sys,trimesh
R="resources"
def jsobj(path):
    import subprocess
    return json.loads(subprocess.run(["node","-e","global.BOOK_TEXT={};require('vm').runInThisContext(require('fs').readFileSync(process.argv[1],'utf8'));console.log(JSON.stringify(Object.values(BOOK_TEXT)[0]))",path],capture_output=True,text=True,check=True).stdout)
pl=jsobj(f"{R}/web/book/lang/pl.js"); en=jsobj(f"{R}/web/book/lang/en.js")
data=open(f"{R}/web/book/book-data.js").read()
pres=re.findall(r'\{id: "([^"]+)", model: "([^"]+)", name: "([^"]+)", shape: "([^"]+)"',data)
show={
"funnel":"Lejek z wklęsłą górą: płaskie warstwy dają schodki na pochyłej górze, non-planar daje gładki łuk; góra z liniami promieniowo od środka.",
"dome":"Kopuła: koncentryczne pierścienie schodków kontra jedna gładka skorupa ze spiralnymi śladami (Turbina).",
"ribbed":"Płyta z żebrami: każde żebro drukowane osobno kontra szczeliny spięte jedną wygiętą warstwą.",
"flared":"Kubek rozszerzany ku górze: nawis ścianki w płaskich warstwach (potrzebne podpory) kontra warstwy stożkowe (bez podpór).",
"bowl":"Misa zwężająca się ku górze: jak kubek, ale ścianki pochylone do środka.",
"torus":"Donut: warstwy opadające w obie strony od okręgu grzbietu, ścianki zbiegają się do osi.",
"wave":"Okrągła podkładka: płaska gładka góra kontra góra w łagodne fale co 6 mm, widoczne jako faktura.",
"lean":"Belka na dwóch nogach: nawis z boku i most między nogami z podporami kontra pochylone warstwy, które opierają każdą linię na poprzedniej, bez podpór.",
"halfwall":"Stożek: schodki na skośnej ściance przy 0,2 mm kontra o połowę niższe schodki z połówkową ścianą zewnętrzną.",
"bracket":"Ramię/wspornik z otworami: wypełnienie pod 45° (krótkie odcinki) kontra linie wzdłuż ramienia jak włókna.",
"strong":"Ucho z otworem pod obciążeniem: ściany w cegiełkę (co druga pół warstwy wyżej), pęknięcie nie idzie prosto.",
"shelf":"Ściana z półką 90°: półka budowana łukami od krawędzi, bez podpór.",
"lwpla":"Skrzydło z pianki LW-PLA: strefy pomalowane różnymi kolorami = inna temperatura i przepływ.",
"vase":"Waza w trybie spiralnym: jedna ścianka, jedna ciągła spirala, brak szwu.",
"draft":"Szybki prototyp: grube warstwy, rzadkie wypełnienie widoczne w przekroju.",
"fine":"Małe detale/kolumny różnej grubości: cienka warstwa, ostre krawędzie.",
"box":"Pudełko z pokrywką: równe ścianki, pokrywka pasuje.",
"housing":"Obudowa elektroniki z tulejami pod wkręty w rogach.",
"mech":"Koło zębate: 6 obwodów i gęsty gyroid w przekroju.",
"voron":"Kątownik w stylu części Vorona: 4 obwody, 40% wypełnienia w przekroju.",
"neon":"Gwiazda/logo neon: tylko 3 obrysy i jedno dno, w środku kanał z taśmą LED świecącą na niebiesko.",
"fender":"Cienki zakrzywiony błotnik samochodowy: dwie ścianki, stała grubość, brim przy stole.",
"large":"Duża obudowa 400 mm: grube warstwy dyszy 0.8, brim w rogach.",
"light":"Lekka rama (drabinka) z rzadkim wypełnieniem sześciennym.",
"tpu":"Elastyczny pierścień/odbój z TPU, ugięty w dłoni.",
"watertight":"Kubek z wodą, która nie przecieka; szew w jednej linii.",
"smooth":"Płaska tabliczka z gładką, prasowaną górą odbijającą światło.",
"tree":"Model z nawisem podpartym podporą drzewiastą (cienkie gałęzie).",
"belt-series":"Pas Belt: rząd identycznych kostek wysuwanych jedna za drugą za przednią rolkę.",
"belt-plates":"Pas Belt: cały stół płytek, potem kolejny stół; płytki zjeżdżają z pasa.",
"belt-long":"Pas Belt: długa listwa 600 mm wychodząca z przodu, segmenty połączone szwem V.",
"belt-cloth":"Pas Belt: ciągła siatka/tkanina wychodząca z drukarki bez końca.",
}
out=[]
for pid,model,name,shape in pres:
    m=trimesh.load(f"{R}/revo_models/{model}.stl")
    out.append({"id":pid,"stl":f"revo_models/{model}.stl","preset":name,"shape":shape,
      "title":{"pl":pl[f"p.{pid}.title"],"en":en[f"p.{pid}.title"]},
      "what":{"pl":pl[f"p.{pid}.models"],"en":en[f"p.{pid}.models"]},
      "why":{"pl":pl[f"p.{pid}.why"],"en":en[f"p.{pid}.why"]},
      "size_mm":[round(x,1) for x in m.extents],"watertight":bool(m.is_watertight),
      "image":f"web/book/img/model-{pid}.jpg","image_should_show":show[pid]})
json.dump({"about":"Baza przykładowych modeli presetów [r]evo Slicer. Każdy wpis: model STL, preset, opisy PL/EN i co ma pokazać obrazek (bez napisów).","models":out},open(f"{R}/revo_models/models.json","w",encoding="utf-8"),ensure_ascii=False,indent=1)
print(len(out))
