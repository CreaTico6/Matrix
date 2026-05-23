# Matrix (standalone)

Programa simples que pede um tempo e faz logout da sessão atual quando esse tempo termina.

## Requisitos

- Linux com X11 ativo
- Biblioteca de desenvolvimento do X11 (`libX11`)

## Compilar

```bash
make
```

## Executar

```

Ao arrancar, o programa pergunta:

- quanto tempo deve ficar ativo antes do logout automático;
- qual é a pass de saída durante a animação.
- se queres rodar o ecrã.

Se estiveres a executar sem terminal interativo, usa os defaults `66` minutos e a pass.

Rotação:

- `n` normal
- `r` right
- `i` invertido
- `l` left

Ajuda:

```bash
Ao arrancar, o programa pergunta apenas quantos minutos queres esperar.
Se deixares vazio, usa `66` minutos.
./matrix --help
