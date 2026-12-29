# Dust Trucks – návrh hry

Stav: schváleno 29. 12. 2026, poté doplněn požadavek na snadný přechod na Unreal. Prošel třemi nezávislými kontrolami (stavitelnost, fyzika, Godot na tomto Macu) a jejich zjištění jsou zapracovaná.

Značení: **[zadání]** řekl zadavatel, **[návrh]** doplnil autor dokumentu a lze to změnit.

## 1. Záměr

Terénní závody v otevřené krajině, které mají působit co nejskutečněji. **[zadání]**

Pořadí priorit:

1. Fyzika auta a chování materiálů, hlavně bahna a písku. Pocit, že se auto opravdu brodí bahnem. **[zadání]**
2. Pocit rychlosti. **[zadání]**
3. Vzhled auta. **[zadání]**
4. Krajina, velikost mapy a počet soupeřů ustupují předchozím bodům. **[návrh]**

Rychlost a bahno nesmějí stát proti sobě. V tempu auto po měkkém povrchu plave a stříká, po zpomalení se boří a musí se vyhrabat. Udržet tempo je hlavní dovednost hráče. **[návrh]**

## 2. Co hráč uvidí

```
 1. TERÉN    [ Písečné duny ]    [ Bahnitý les ]  [ Kamenitý kaňon ]
 2. AUTO     [ Závodní speciál ] [ Lehká bugina ] [ Těžký náklaďák ]
 3. JÍZDA    [ Volně ]  [ Závod ]
```

Výběr terénu a typu auta na začátku je **[zadání]**. Konkrétní trojici terénů a aut i oba režimy zadavatel viděl a přijal jako rozsah pro začátek.

- **Terény** jsou samostatné otevřené krajiny. Každá má jeden hlavní povrch, ostatní se v ní objevují jako zpestření.
- **Volná jízda:** hráč jezdí kamkoli bez cíle a času. Auto lze vrátit na kola a přenést na start.
- **Závod:** okruh s průjezdními body v daném pořadí. Mezi nimi si hráč volí stopu sám. První okruh má 4–5 km a jede se na tři kola. **[návrh]**
- **Koleje zůstávají:** v dalším kole hráč najede do svých stop a vidí je s předstihem. Před novým pokusem o závod se terén obnoví, aby byly časy srovnatelné. **[návrh]**
- **Náročnost:** realistická jízda bez pomocných systémů. Kdo v závodě uvízne nebo se převrátí, může se vrátit na trať za cenu 10 sekund. **[návrh]**

### Auta

| Auto | Charakter | Výchozí hodnoty **[návrh]** |
|---|---|---|
| Závodní speciál | nejrychlejší, velké zdvihy a skoky | 2 000 kg, zdvih 350 mm, kola 920 mm, 4×4 |
| Lehká bugina | mrštná, snadno do smyku, boří se málo | 900 kg, zdvih 450 mm, kola 800 mm, zadní náhon |
| Těžký náklaďák | setrvačný, boří se hluboko, prohrabe se | 8 500 kg, zdvih 300 mm, kola 1 250 mm, 4×4, redukce |

Rozdíly mezi auty musí plynout z jejich parametrů a jednoho společného modelu, ne ze zvláštních pravidel. Buginu a náklaďák doplní jejich vlastní plány.

**Závodní speciál podrobněji** (hmotnost, zdvih, kola a šířka vycházejí z pravidel FIA pro T1+, zbytek je výchozí odhad k ladění): šířka 2,3 m, rozvor 2,95 m, těžiště 0,65 m, světlá výška 0,40 m, pneumatika široká 320 mm s tlakem 1,5 baru, neodpružená hmota 65 kg na kolo, výkon 290 kW, uzavíratelné diferenciály, redukce. Rychlost 170 km/h omezuje pohon, ne umělý strop.

## 3. Rozsah

**První verze (tento návrh):** závodní speciál, bahnitý les, volná jízda, závod na čas proti vlastnímu nejlepšímu průjezdu, menu výběru. Ostatní terény a auta jsou v menu vidět jako „připravuje se“.

**Následuje, každé s vlastním plánem:** písečné duny s buginou, kamenitý kaňon s náklaďákem, soupeři řízení počítačem.

**Mimo rozsah:** hra po síti, mechanické poškození, úpravy a vylepšování auta, kariéra, dynamické počasí, střídání dne a noci, proudící voda, jiné platformy než tento Mac.

**Co by byl neúspěch, i kdyby hra technicky fungovala:**

- bahno, které jen vypadá, ale jízdu neovlivňuje
- pomalé plazení místo závodů
- trhaný obraz
- auto, které drží na povrchu jako přilepené
- čisté auto jako hračka zasazená do špinavé krajiny

## 4. Omezení

- MacBook s M4 Pro (14 jader CPU, 20 jader GPU), 48 GB RAM, displej 3024 × 1964 s proměnnou frekvencí do 120 Hz, macOS 27, asi 188 GB volného místa.
- Stabilních 60 FPS. Obraz se vykresluje v nižším rozlišení a dopočítává.
- Referenční nastavení pro měření: displej pevně na 60 Hz, zapnutá synchronizace, napájení ze sítě. Zkušební plocha ukáže, jestli je obraz stejně plynulý i bez přepnutí displeje.
- Vývoj vede AI agent přes soubory a příkazovou řádku. Zadavatel hraje a hodnotí pocit z jízdy.
- K sestavení stačí nainstalované Command Line Tools. Doplní se Godot 4.8 (66 MB) a SCons, Blender (360 MB) až pro krok 2. Potřebný Python 3.13 už je nainstalovaný.
- Hra je nekomerční. Zdrojový kód je veřejný pod licencí MIT, převzaté modely a textury si nechávají vlastní licenci a jejich autoři jsou uvedení v `THIRD_PARTY.md`. **[zadání]**
- Nic se nekupuje. Modely, textury a zvuky jsou zdarma s licencí, která dovoluje nekomerční sdílení, nebo se vytvoří. **[zadání]**
- Ovládání: začíná se na klávesnici, druhý je ovladač PS5 (DualSense). **[zadání]** Na klávesnici se plyn a řízení dávkují postupně, aby šlo jemně přidat. Vibrace mají dvě úrovně síly a žádná důležitá informace není jen v nich. S proměnlivým odporem spouští na Macu se nepočítá, dokud se neověří. **[návrh]**

## 5. Zvažované cesty

| Cesta | Přínos | Cena |
|---|---|---|
| **Godot + vlastní jádro (vybráno)** | rychlé ladění, textové soubory, žádný účet ani plné Xcode | slabší světlo a odlesky než v Unrealu |
| Unreal + vlastní jádro | nejlepší hotový vzhled | 60 FPS nejspíš jen se sníženou kvalitou, hlášené pády a záseky na Macu, účet u Epicu a plné Xcode |
| Vlastní vykreslování v Metalu | nejvyšší strop a plná kontrola | vše včetně světla, stínů a vegetace se píše od nuly |

Godot vybral zadavatel. Fyziku bahna je nutné napsat vlastní ve všech třech cestách.

## 6. Architektura

Hra musí jít snadno vyzkoušet v Unrealu nebo na něj celá přejít. **[zadání]** Godot je proto jen jedna z vyměnitelných slupek:

```
              JÁDRO (C++, vlastní vlákno)
              auto · půda · kolize · hroudy bahna
              pravidla hry · kamera · řízení · zvuk
                          │
                 jedno rozhraní v čistém C
          ┌───────────────┼───────────────┐
       GODOT           UNREAL         BEZ OBRAZU
     první slupka   druhá slupka    testy a záznamy
          └───────────────┼───────────────┘
              společná data: modely glTF,
              textury PNG, nastavení JSON
```

- **V jádře je vše, co rozhoduje o pocitu ze hry:** fyzika, chování kamery, dávkování plynu a řízení, pravidla závodu i výsledný zvuk jako hotové vzorky. V obou enginech se proto jede stejně.
- **Slupka jen** čte vstupy, kreslí stav, přehrává zvuk a převádí jednotky a osy. Herní logika v ní být nesmí.
- **Rozhraní je v čistém C** s číslem verze, v metrech a sekundách. Neobsahuje typy žádného enginu.
- **Data jsou společná** ve formátech, které umí načíst oba enginy. Materiály popisuje společný soubor, shadery má každý engine vlastní.
- **Hlídá to test:** jádro se překládá a celá zkušební jízda projede bez jakéhokoli enginu. Stejný záznam vstupů musí ve všech slupkách dát stejný výsledek.
- **Předávání dat:** jádro nikdy nevolá engine. Po každém kroku zveřejní neměnný snímek stavu. Slupka vykresluje plynulý přechod mezi posledními dvěma, tedy se zpožděním asi 4 ms. Změněné dlaždice půdy mají číslo verze a na GPU je nahrává hlavní vlákno.
- **Vstup** se zaznamenává s číslem kroku, takže se jízda dá přesně zopakovat.
- **Kolizní data** krajiny a kamenů jsou v neutrálním souboru, který čte jádro i slupky.
- **Půda se počítá na CPU.** Na GPU se přesune jen tehdy, když to měření vynutí. Síly na kolech nikdy nečekají na data z GPU.
- **Verze Godotu je 4.8.** Verze 4.7.2 má na Macu chybné dopočítávání obrazu, takže slouží nejvýš k porovnání.

## 7. Půda

**Síť:** buňka 5 cm, dlaždice 32 × 32 buněk. Buňka drží výšku pevného podkladu, tloušťku měkké vrstvy, vlhkost, zhutnění, rychlost toku a hloubku vody.

**Tři oddělené rozsahy:**

| Rozsah | K čemu |
|---|---|
| Styčné plochy kol a podvozku | čtení a odebírání půdy v kroku fyziky |
| Bdělé dlaždice | sesypávání a tečení 60× za sekundu u auta, za autem méně často |
| Viditelné koleje | vykreslení uložených dlaždic s ubývajícím detailem do 120 m, dál jen barva a lesk |

- Dlaždice usne, až se hmota ustálí, ne když auto odjede. Pokud ji uspí limit výkonu, zbývající pohyb se po návratu dopočítá podle uplynulého času.
- Ukládají se jen skutečně změněné dlaždice jako rozdíl proti původní krajině. Limit paměti je 2 GB, nejstarší stopy se pak zjednoduší.
- **Zachovává se hmotnost**, ne objem. Počítá se i bahno ve vzduchu a na autě. Zhutnění mění hustotu.
- Fyzika a obraz vycházejí ze stejných výšek. U kol se smějí lišit nejvýš o 2 cm.

| Materiál | Chování |
|---|---|
| Písek | sesype se nad sklon asi 34°, v rychlosti nese, při pomalé jízdě topí |
| Mokré bahno | teče, kolej se během minut částečně zavře, ale znatelná stopa zůstane |
| Tuhé bahno | drží stěny kolejí, láme se, samo se nezavírá |
| Štěrk a hlína | téměř pevné, mělká stopa, prach |
| Kameny | pevné kolizní tvary, zčásti zasypané fungují jako pevný podklad |
| Voda v brodu | stálá hladina, odpor, nadnášení, stříkání, omývá bahno; neproudí |

## 8. Auto a povrch

Jeden model pro všechny rychlosti:

- **Zaboření** plyne ze zatížení a pevnosti půdy. Dobíhá podle skutečné doby kontaktu.
- **Nadnášení v rychlosti** závisí na rychlosti a na ploše, která je opravdu ponořená. Jak se kolo zvedá, slábne. Část váhy nesená tímto způsobem nedává záběr, takže plovoucí auto hůř zatáčí.
- **Odpor** se skládá ze stlačení půdy, odhrnování hmoty a stěn kolejí.
- **Boční síly:** smyk ve směru skutečného klouzání, omezený pevností půdy. Stěna koleje kolo vede nebo vyhodí a bok pneumatiky odhrnuje bahno.
- **Podvozek v bahně:** spodek, prahy, nárazníky a nápravy mají vlastní body kontaktu. Bahno je brzdí i nese, takže auto může zůstat viset na břiše s odlehčenými koly.
- **Prokluz** odebírá hmotu podle vzorku a rychlosti prokluzu a hází ji dozadu. V ladění je i záložní, jednodušší výpočet zahrabávání.
- **Sání** drží stojící kolo a při vyproštění povolí s trhnutím.
- **Zanesený vzorek** ztrácí záběr, vysoké otáčky kola ho vyčistí.
- **Kameny:** kolo se testuje po celé dráze mezi kroky, aby je v rychlosti nepřeskočilo. Pneumatika se na nich pružně prohne.

**Kontrolní křivka odporu:** vysoký při rozjezdu, nejnižší kolem 35–40 km/h, druhý vrchol asi mezi 75 a 150 km/h. Vychází z měření tažené letecké pneumatiky v jílu a písku (SAE 710181, k dispozici jen abstrakt), takže se přebírá tvar, ne hodnoty. Křivka slouží ke kontrole součtu sil, nepřičítá se k nim. Druhý vrchol bude mírnější, aby rychlá jízda bavila. **[návrh]**

**Jak se dá vyprostit:** mírný prokluz táhne auto ven, dlouhé protáčení ho zahrabe. Pomáhá zpátečka, rozhoupání, redukce a uzávěrky. Samotné stání auto nikdy nezaboří natolik, že by se nedalo vyjet.

**Kroky výpočtu:** karoserie 240× za sekundu; svislý pohyb kol, jejich otáčení, pohon a kontakt s půdou 960× za sekundu. Tuhé kontakty a otáčení kol používají výpočet stabilní i při stání a při plném plynu v zapadnutém stavu.

Rychlá jízda hlubokým bahnem nemá ověřený vzor. Hodnoty proto musí být za běhu nastavitelné posuvníky.

## 9. Pocit rychlosti

Podle očekávaného přínosu:

1. Stabilní plynulost má přednost před efekty.
2. Záběr kamery se s rychlostí plynule rozšiřuje z asi 62° na 78°.
3. Kamera je nízko, sleduje auto s pružným zpožděním a drží klidný horizont. Druhý pohled je z kapoty.
4. Detail těsně u stopy: kameny, tráva, větve, koleje, místy úzké průjezdy.
5. Zvuk motoru, větru, kamínků a podvozku podle skutečného stavu auta. Každé auto má vlastní motor: závodní speciál dvanáctiválec **[zadání]**, bugina plochý čtyřválec a náklaďák řadový šestiválec diesel (návrh). Popis motorů je v `data/engine_sounds.json`.
6. Rozmazání pohybu a otřesy jsou slabé a dají se vypnout.

## 10. Vzhled auta a bahna

- Karoserie, kola, ramena nebo nápravy a tlumiče jsou samostatné díly a viditelně pracují podle fyziky.
- Špína přibývá podle toho, co kola odhodí a kam se auto ponoří. Maska drží tloušťku bahna, vlhkost a prach. Mokré bahno se leskne, suché zesvětlá, voda ho omývá.
- Na kolech, v podbězích a na prazích má bahno skutečný objem a odpadává.
- Odlétající hroudy počítá jádro a kreslí se jako pevné kusy. Průhledné částice jsou jen jemná tříšť a prach, protože dopočítávání obrazu je může rozmazat.
- Bez reklamních log a znaků výrobce, vlastní závodní polep. **[návrh]**

**Požadavky na model auta:** oddělené díly s použitelnými osami, povolené úpravy, textura bez překryvů pro masku špíny, ověřitelný původ.

## 11. Krajina bahnitého lesa

- Plocha 2 × 2 km s výhledem na vzdálené kopce. **[návrh]**
- Rozježděné lesní cesty, bažinaté louky, brody, kamenité stoupání a jeden písčitý úsek.
- Hluboké bahno je umístěné záměrně a má vždy objezd, který je delší nebo technicky těžší.
- Nízké slunce po dešti, aby mokré povrchy vynikly.
- Povrchy a kameny přednostně z Poly Haven a ambientCG (CC0). U každého zdroje se eviduje adresa, autor, licence a datum.

## 12. Postup a kontrolní body

Po každém kroku zadavatel jezdí a rozhodne, jestli se pokračuje.

1. **Zkušební plocha:** jednoduchý okruh s rovinkou 600 m a polem s bahnem, pískem a kameny. Náhradní model auta, posuvníky, stříkající bahno, základní zvuk motoru a bahna, základní mokrý povrch. Ověří se i způsob dopočítávání obrazu a maska špíny.
2. **Vzhled:** model auta podle části 14, špína s objemem, světlo, mokré bahno zblízka.
3. **Bahnitý les:** krajina, brody, volná jízda, menu.
4. **Závod:** okruh, čas, návrat na trať, průjezd vlastního nejlepšího času jako duch.

**Vyzkoušení Unrealu** je možné kdykoli po kroku 1. Připraví se slupka, která spustí stejnou zkušební plochu, a oba enginy se porovnají vedle sebe: vzhled, plynulost a rychlost úprav. Přeložit a ověřit ji lze až po instalaci Unrealu a plného Xcode, kde účet a přihlášení zařídí zadavatel. Při přechodu se nově dělají jen shadery, světlo, vegetace a menu; auto, bahno, kamera, zvuk a závod zůstávají.

## 13. Kdy je hotovo

**Pocit na zkušební ploše (hodnotí zadavatel):**

- Zapadne, když v bahně protáčí kola, a dostane se ven citlivějším plynem nebo rozhoupáním.
- Stejný úsek bahna v tempu projede a pomalu v něm uvízne.
- Po návratu najde vlastní koleje, vidí je aspoň 60 m předem a auto na ně reaguje.
- Řekne, že má pocit skutečného brodění a rychlosti.

**Výkon:** 15 minut souvislé jízdy na zahřátém stroji, znovu ověřeno v hotovém lese:

- práce CPU do 12 ms a GPU do 13 ms v 99 % snímků
- nejvýš 0,1 % vynechaných obnovení obrazu, žádný zásek nad 50 ms

**Automatické testy jádra** (meze jsou výchozí a upřesní je plán):

| Test | Mez |
|---|---|
| Zachování hmotnosti po 10 minutách jízdy | chyba do 0,1 % |
| Odpor při 5, 20, 40, 80 a 120 km/h | tvar podle kontrolní křivky |
| Uvíznutí a vyproštění podle nahraného plynu | daná vzdálenost a čas |
| Zahrabání po 3 s stálého prokluzu | cílová hloubka pro každý materiál |
| Spodek auta na bahně | klesne zatížení kol |
| Sklon sesypaného písku | 34 ± 2° |
| 170 km/h přes koleje 5 a 10 cm pod úhlem 0, 15 a 90° | auto se ustálí do 1,5 s |
| Kámen 15 cm při 20, 80 a 150 km/h | náraz se vždy započítá |
| Stání ve svahu, plný plyn v zapadnutí, dopad po skoku | žádné kmitání |
| Stejný záznam jízdy | stejný výsledek |

## 14. Model závodního speciálu

Zadavatel rozhodl, že se nic kupovat nebude: model se vytvoří, nebo se použije bezplatný pro osobní použití.

**Základ [návrh]:** [Trophy Truck Chassis W Body](https://sketchfab.com/3d-models/trophy-truck-chassis-w-body-924b4106827c42058262fd144a0c8e00), autor UnforgettableName, 137 769 trojúhelníků, licence CC BY-NC (nekomerční použití s uvedením autora). Podle náhledu má karoserii pickupu, trubkový rám, dlouhé zdvihy a kola s vymodelovaným vzorkem. Autor uvádí, že karoserii modeloval podle vlastního auta.

**Co chybí a dodělá se v Blenderu:** textury a materiály, rozložení povrchu pro masku špíny, oddělení pohyblivých dílů, závodní polep, světla, detaily předku a kabiny, bahno s objemem.

**Záloha:** stejný podvozek bez karoserie a vlastní karoserie. Celé auto od nuly je až poslední možnost, protože na detail zblízka by vypadalo nejhůř.

Rozdělení dílů a kvalita sítě se ověří až po stažení, ke kterému je potřeba přihlášení zadavatele na Sketchfab. Zkušební plocha na model nečeká, jezdí se na ní s náhradním.

Vynechané jsou modely, které vypadají jako vytažené z jiných her, a modely se zákazem použití s AI.

## 15. Ponecháno na stavbě

Rozdělení kódu, knihovna pro pevné kolize, přesné rovnice a hodnoty půdy, způsob vykreslení deformované sítě, poměr a metoda dopočítávání obrazu, řešení odrazů a nepřímého světla, tvorba vegetace, zdroje zvuků.
