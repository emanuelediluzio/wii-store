# wii-store — scheletro

> 🧱 **Scheletro, non funzionante.** Il server della libreria funziona (provato
> in locale con un disco finto); l'app per Wii ha struttura, schermate e
> logica di installazione, ma rete e JSON sono da implementare (`TODO` nel codice).
> Non è ancora stata compilata: serve devkitPro.

Uno store che gira **sulla Wii**: sfogli la libreria dei **tuoi** backup
(dischi che possiedi, copiati con CleanRip) tenuta sul Linux di casa, scegli
la periferica e il gioco viene installato direttamente sulla chiavetta/disco
USB, pronto per **USB Loader GX**. Niente più passaggio chiavetta → Mac.

## Architettura

```
 Linux di casa                                   Wii (Homebrew Channel)
┌──────────────────────────────┐   HTTP (LAN)   ┌──────────────────────────────┐
│ library_server.py            │◄──────────────►│ wii-store (boot.dol)         │
│  • scansiona ~/wii/library   │   catalogo     │  • sceglie SD / USB          │
│    (.iso / .wbfs)            │   JSON         │  • lista giochi              │
│  • wit → .wbfs diviso 4 GiB  │                │  • scarica le parti con      │
│    (cache)                   │   file con     │    ripresa (Range)           │
│  • serve i file con Range    │   Range        │  • usb:/wbfs/Titolo [ID]/    │
└──────────────────────────────┘                └──────────────────────────────┘
        ▲ Tailscale (da fuori casa: API e telefono)
```

Perché la conversione la fa il server: convertire ISO → WBFS sulla Wii è
lento e complicato; `wit` sul Linux lo fa in pochi secondi/minuti e la Wii
deve solo scaricare e scrivere file. Così l'app Wii resta piccola.

## Struttura

```
store/
├── server/library_server.py   server della libreria (Python, solo stdlib)
└── wii/
    ├── Makefile               template devkitPPC per Wii
    ├── meta.xml               scheda per l'Homebrew Channel
    ├── config.example.ini     → sd:/apps/wii-store/config.ini
    └── source/
        ├── main.c             flusso: periferica → lista → dettaglio → installa
        ├── config.c/.h        legge config.ini                      ✅
        ├── storage.c/.h       monta SD/USB, spazio, cartelle USBLGX  ✅
        ├── install.c/.h       prepara, controlla spazio, scarica,    ✅ logica
        │                      riprende, rinomina alla fine
        ├── catalog.c/.h       API del server                        ⏳ JSON
        ├── http.c/.h          client HTTP su socket libogc           ⏳
        ├── ui.c/.h            interfaccia testuale (console)        ✅ base
        └── homebrew.c/.h      sezione Open Shop Channel             ⏳
```

## Avvio del server (sul Linux)

```bash
sudo apt install wit        # Wiimms ISO Tools (o da wit.wiimm.de)
python3 store/server/library_server.py --library ~/wii/library --cache ~/wii/cache
```

## API (v1)

| Metodo | Percorso | Risposta |
|---|---|---|
| GET  | `/api/v1/games` | `{"games":[{"id","title","platform","region","size","state"}]}` |
| GET  | `/api/v1/games/<ID>` | come sopra + `"parts":[{"name","size"}]`, `"install_dir"`, `"error"` |
| POST | `/api/v1/games/<ID>/prepare` | `202 {"id","state"}` — avvia `wit` in background |
| GET  | `/api/v1/files/<ID>/<ID>.wbfs` (`.wbf1`…) | il file; `Range: bytes=N-` → `206` |
| POST | `/api/v1/rescan` | rilegge la cartella della libreria |
| GET  | `/api/v1/covers/<ID>.png` | ⏳ non implementato |

`state`: `not_prepared` → `preparing` → `ready` (oppure `error`).

## Compilare l'app Wii

```bash
# devkitPro: https://devkitpro.org/wiki/Getting_Started
sudo dkp-pacman -S wii-dev
cd store/wii && make
WIILOAD=tcp:<IP-della-Wii> make run    # la invia all'Homebrew Channel
```

Per installarla: `boot.dol` + `meta.xml` in `sd:/apps/wii-store/`, più
`config.ini`.

## TODO

**Per far funzionare il primo giro**
- [ ] `http.c`: GET/POST e download a blocchi con `Range` (vedi commenti nel file)
- [ ] `catalog.c`: parsing JSON (consigliato cJSON copiato in `source/`)
- [ ] compilare con devkitPPC e sistemare gli errori
- [ ] prova reale: un tuo backup → server → Wii → USB Loader GX lo vede e parte
- [ ] verificare le opzioni di `wit` usate (`--split-size`, `--psel data`)

**Dopo**
- [ ] annullamento pulito (B) e `INST_CANCELLED`
- [ ] attesa preparazione con messaggio e annullamento
- [ ] copertine: il server le scarica una volta da GameTDB e le serve; la Wii
      le copia anche nella cartella copertine di USB Loader GX
- [ ] interfaccia grafica con GRRLIB (griglia di copertine, puntatore IR)
- [ ] controller Classic e GameCube
- [ ] giochi GameCube → `/games/Titolo [ID]/game.iso` per Nintendont
- [ ] formati `.rvz` / `.nkit` sul server
- [ ] sezione homebrew: il server fa da proxy all'Open Shop Channel (HTTPS → HTTP in LAN)
- [ ] dal telefono: pagina web sul server per mettere in coda un'installazione
- [ ] partizioni NTFS (oggi solo FAT32)

## Note

- Solo per i tuoi backup: il progetto non scarica giochi da internet.
- Il server non ha autenticazione: tienilo in LAN / tailnet, mai esposto su internet.
