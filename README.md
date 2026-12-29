# groad

Carrera retro estilo *Road Fighter* en **C puro TrueColor (24-bit)** con paleta **Gruvbox Material** (`#282828`), solo ASCII y sin flags.

![groad](assets/preview.png)

## Compilar e instalar

```bash
make
make install   # instala en ~/.local/bin/groad
```

## Uso

```bash
groad
```

Tu auto rojo esquiva automáticamente tráfico (autos azules/amarillos/verdes, camiones, manchas de aceite), recoge bidones de gasolina (`[F!]`) y ocasionalmente **Superman** aparece volando al lado derecho de la carretera.

## Controles en vivo

- `a` / `d` / `←` / `→` / `h` / `l`: controlar el auto manualmente (vuelve a piloto automático tras 2.5 s)
- `s`: invocar a Superman volando
- `Space` / `p`: pausar / reanudar
- `r`: regenerar
- `q` / `Esc` / `Ctrl+C`: salir
