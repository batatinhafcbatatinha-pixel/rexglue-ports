# rexglue-ports

[English](../README.md) | **Português (Brasil)**

**Download:** [Windows](https://github.com/batatinhafcbatatinha-pixel/rexglue-ports/releases/latest/download/rexglue-ports-windows.zip) (código-fonte + `Launcher.exe`: descompacte e abra `Launcher.exe`) · [Linux](https://github.com/batatinhafcbatatinha-pixel/rexglue-ports/releases/latest/download/rexglue-ports-linux.zip) · [macOS](https://github.com/batatinhafcbatatinha-pixel/rexglue-ports/releases/latest/download/rexglue-ports-macos.zip) (só código-fonte, quebras de linha LF, sem launcher: compile como diz [LINUX_MACOS.md](LINUX_MACOS.md); os arquivos de build do macOS não foram testados).

Ports nativos para PC de jogos de Xbox 360, **gerados a partir do seu próprio disco**, sobre o recompilador estático
[ReXGlue](https://github.com/rexglue) (PowerPC para C++). **Nenhum conteúdo dos jogos fica guardado aqui: nem imagem de
disco, nem executável, nem dados do jogo, nem código gerado.**

O que os ports acrescentam ao código recompilado é nativo: um renderizador Direct3D 11 (também em Vulkan via DXVK,
DXVK native no Linux e DXMT no macOS), áudio XMA decodificado no host, o menu de configurações de PC dentro do jogo (F1)
e entrada moderna de teclado, mouse e controle. Esses ports não usam a emulação de GPU do SDK.
`python tools/settings_check.py games/<jogo>` confere se as configurações do launcher chegam a um port compilado:
grava cada chave no ini do jogo, roda por alguns segundos e lê as linhas `[pc] settings` e `[pc] fps` do log.

O caminho genérico, `tools/x360port`, usa **ReXGlue SDK v0.12.0** e sua emulação de GPU Xenos.
Os pacotes incluem Vulkan e, no Windows, D3D12; `gpu.driver` seleciona o renderizador.
Os ports em `games/` continuam no SDK v0.10.1 pelos próprios `kit.json`, com renderizadores nativos.
`prepare` gera o projeto e o código traduzido; `compile` apenas compila. A etapa opcional
`scan` executa explicitamente o hook de dump antes do código convidado e recompila com as entradas descobertas.

## Como jogar

Windows 10/11 x64. Cerca de 15 GB livres e de 15 a 60 minutos para a primeira compilação de um jogo.

1. Obtenha este repositório, de um destes jeitos:
   - `git clone --recurse-submodules https://github.com/batatinhafcbatatinha-pixel/rexglue-ports.git`, ou
   - **Code > Download ZIP** e descompacte, ou
   - só o [`Launcher.exe`](https://github.com/batatinhafcbatatinha-pixel/port-installer/releases/latest/download/Launcher.exe):
     execute, escolha rexglue-ports e uma pasta, e ele baixa este repositório lá.
2. Execute **`Launcher.cmd`** (na primeira vez ele baixa o `Launcher.exe` das
   [releases do port-installer](https://github.com/batatinhafcbatatinha-pixel/port-installer/releases)).
3. Clique em **CHOOSE ISO...** e escolha a imagem do seu disco (`.iso` Redump ou XISO). O jogo é reconhecido pelo `default.xex`.
4. Confirme **Install**. O launcher instala o que estiver faltando (Python, Visual Studio C++ Build Tools, LLVM/Clang, CMake,
   Ninja), copia e confere os arquivos do jogo, traduz o código do jogo e o compila. Etapas já concluídas são puladas na
   próxima vez. Log: aba **Install** e `games/<game>/setup-log.txt`.
5. **PLAY**. **PC settings** no launcher, ou o menu F1 dentro do jogo: modo de vídeo, monitor, taxa de atualização, V-Sync,
   limite de quadros, resolução interna, MSAA, efeitos, controles, idioma, volume.

Cada pasta de jogo também tem seu próprio `Setup.cmd`, que faz o mesmo só para aquele jogo.

## Capturas de tela

Cada port no ponto mais avançado que alcança hoje.

<table>
  <tr>
    <td align="center" width="50%">
      <img src="screenshots/street3.jpg" alt="FIFA Street 3" width="100%"><br>
      <b>FIFA Street 3</b><br>
      <sub>Xbox 360 &middot; uma partida, Brasil contra Inglaterra</sub>
    </td>
    <td align="center" width="50%">
      <img src="screenshots/street4.jpg" alt="FIFA Street (2012)" width="100%"><br>
      <b>FIFA Street (2012)</b><br>
      <sub>Xbox 360 &middot; uma partida em andamento</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="screenshots/bf2mc.jpg" alt="Battlefield 2: Modern Combat" width="100%"><br>
      <b>Battlefield 2: Modern Combat</b><br>
      <sub>Xbox 360 &middot; a primeira missão da campanha</sub>
    </td>
    <td align="center" width="50%">
      <img src="screenshots/madagascar3.jpg" alt="Madagascar 3" width="100%"><br>
      <b>Madagascar 3</b><br>
      <sub>Xbox 360 &middot; o hub do circo, jogando como Alex</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="screenshots/copa2014.jpg" alt="2014 FIFA World Cup Brazil" width="100%"><br>
      <b>2014 FIFA World Cup Brazil</b><br>
      <sub>Xbox 360 &middot; uma partida, Brasil contra Argentina</sub>
    </td>
    <td align="center" width="50%">
      <img src="screenshots/wc2010.jpg" alt="2010 FIFA World Cup South Africa" width="100%"><br>
      <b>2010 FIFA World Cup South Africa</b><br>
      <sub>Xbox 360 &middot; uma partida, Inglaterra contra Alemanha</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="screenshots/doritos.jpg" alt="Doritos Crash Course" width="100%"><br>
      <b>Doritos Crash Course</b><br>
      <sub>Xbox 360 &middot; primeira fase, USA 1</sub>
    </td>
  </tr>
</table>

## Estrutura

| Pasta | O que contém |
| --- | --- |
| [`games/`](../games/) | uma pasta por jogo: manifesto, hooks, código nativo específico do jogo, scripts de build e de execução |
| [`shared/src/`](../shared/src/) | as camadas nativas que os jogos compartilham (veja abaixo) |
| `tools/port-installer` | o instalador/launcher dos arquivos do jogo (submódulo: `git submodule update --init`) |
| `launcher.json`, `Launcher.cmd` | a lista de jogos do launcher e o script que o baixa |

Camadas compartilhadas (`shared/src`):

- `platform/` - janela, compilador de shaders, subconjunto de Win32 para Linux/macOS, fontes
- `pc_settings.*`, `pc_font.*`, `script_input.h` - o menu de configurações de PC (cada jogo mantém seu próprio visual em `pc_theme.cpp`)
- `native_audio/` - decodificação XMA e saída de áudio (FIFA Street 3, BF2: Modern Combat, Madagascar 3, Doritos)
- `native_gpu/` - o renderizador Xenos de Madagascar 3, BF2: Modern Combat e Doritos
- `native/` - o renderizador e o áudio da família de engine do FIFA Street 2012 (FIFA Street, 2014 FIFA World Cup, 2010 FIFA World Cup)

O `project/src/port_game.h` de cada jogo define `PORT_GAME` (ids em `shared/src/port_games.h`) e os endereços do guest
de que o código compartilhado precisa; o comportamento que difere entre jogos é selecionado com `#if PORT_GAME == PORT_GAME_<NAME>`.

## Licença

O código e as ferramentas próprios dos ports: MIT ([LICENSE](../LICENSE)); avisos de terceiros em [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md), no `NOTICE.md` de cada jogo e em
`licenses/`. Os jogos, seu código, marcas e recursos pertencem às suas publicadoras e detentores de direitos; estes
ports não são afiliados a eles nem à Microsoft, nem endossados por eles.
