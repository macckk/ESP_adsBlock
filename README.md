# ESP32 ADS Block

<p align="center"><img src="docs/img/esp32-nodemcu.png" alt="Placa ESP32 NodeMCU (DevKit) usada no projeto" width="260"></p>
<p align="center"><sub>Placa usada no projeto: ESP32 NodeMCU (DevKit)</sub></p>

> Bloqueador de anúncios e rastreadores para a rede toda, rodando em um **ESP32** de poucos reais.
> Funciona como um servidor DNS "sinkhole" (a ideia do Pi-hole), com portal de configuração de WiFi,
> painel web, histórico por dia e atualização de listas de bloqueio direto no chip.

🇬🇧 [English version](README.en.md)

---

## Sumário

- [O que é](#o-que-é)
- [Recursos](#recursos)
- [Como funciona](#como-funciona)
- [O que você precisa](#o-que-você-precisa)
- [Instalação rápida](#instalação-rápida)
- [Configurar o WiFi](#configurar-o-wifi)
- [Colocar o roteador para usar o ESP32](#colocar-o-roteador-para-usar-o-esp32)
- [Usando o painel web](#usando-o-painel-web)
- [Limitações](#limitações)
- [Segurança e privacidade](#segurança-e-privacidade)
- [Desempenho](#desempenho)
- [Estrutura do repositório](#estrutura-do-repositório)
- [Documentação](#documentação)
- [Contribuindo](#contribuindo)
- [Licença e créditos](#licença-e-créditos)

---

## O que é

Quase todo anúncio e rastreador da internet vem de um endereço (domínio) conhecido, como
`ads.doubleclick.net`. Antes de qualquer aparelho carregar um desses endereços, ele pergunta ao
servidor DNS: *"qual é o IP de ads.doubleclick.net?"*.

Este projeto coloca um ESP32 no lugar desse servidor DNS:

- se o domínio está na lista de bloqueio, o ESP32 responde `0.0.0.0` e o anúncio **não carrega**;
- se não está, ele pergunta ao DNS de verdade (por padrão `1.1.1.1`) e repassa a resposta.

Como só as **consultas DNS** (pacotes minúsculos) passam pelo ESP32, e não o tráfego de vídeo,
downloads ou páginas, **a navegação não fica mais lenta**. Os dados continuam indo direto pelo roteador.

## Recursos

**Bloqueio**
- Lista embutida de ~90 domínios comuns de anúncios e rastreadores (funciona logo de cara).
- **Lista grande opcional** (por padrão a [StevenBlack/hosts](https://github.com/StevenBlack/hosts),
  ~80 mil domínios), baixada pelo próprio ESP32 em ~40 segundos e guardada na flash.
- Bloquear um domínio bloqueia também todos os seus subdomínios.
- **Mitigação de DNS sobre HTTPS (DoH):** bloqueia os nomes dos principais provedores de DoH (`dns.google`, `cloudflare-dns.com`, `dns.quad9.net`…) e responde NXDOMAIN aos "canários" do Firefox e do iCloud Private Relay, para que desliguem o DoH nesta rede (veja [limites](#limitações)).
- **Lista de permitidos** (tem prioridade sobre qualquer bloqueio) e **lista própria** de bloqueios, ambas editáveis pela web.

**Rede**
- **WiFiManager**: na primeira vez (ou ao trocar de rede) o ESP32 abre um portal para você escolher a rede WiFi.
- Servidor DNS com **cache** (60 s) e encaminhamento **assíncrono** (várias consultas ao mesmo tempo).
- Horário pela internet (NTP, fuso de Brasília).
- **Senha do painel** (opcional): usuário `admin`, definida no portal de WiFi ou no próprio painel.
- **Nome na rede:** o painel abre também em `http://adsblock.local/` (mDNS), sem precisar descobrir o IP.
- **DNS de origem à escolha** (Cloudflare, Google ou Quad9) com **reserva automática**: se o servidor em uso ficar mudo, o ESP32 troca sozinho para o outro.

**Painel web (porta 80)**
- Cartões com consultas, bloqueadas (%), cache, tamanho da lista e tempos de resposta.
- **Clientes**: quem está consultando (IP, nome automático ou dado por você, consultas e bloqueios).
- **Últimos bloqueados**: sem repetição, com contagem e o aparelho que pediu, e botão **Liberar** em cada um.
- **Histórico por dia** salvo na flash (60 dias), com página de detalhe e **exportação CSV**.
- **Gráfico de hoje, por hora** (consultas e bloqueios), guardado junto do histórico.
- **Pausa do bloqueio** por 10 ou 30 minutos com um clique, para testar um site que quebrou.
- **Atualização automática** semanal da lista grande (às 4h), opcional.
- Informações do hardware: chip, flash, RAM, WiFi, MAC, firmware, temperatura, motivo do último reinício.
- Tema claro/escuro, layout em 2 colunas, responsivo (celular, tablet, desktop).

## Como funciona

```
 Celular / PC / TV                  ESP32 ADS Block                     Internet
 ───────────────                    ───────────────                     ────────
 "IP de ads.exemplo.com?" ───────►  está na lista de bloqueio?
                                      │ sim ──► responde 0.0.0.0  (anúncio não carrega)
                                      │ não ──► está no cache? ── sim ─► responde
                                      │                         └─ não ─► pergunta ao 1.1.1.1 ──► resposta
 "IP de google.com?"     ◄───────────┘                                    (guarda no cache)

 O tráfego de verdade (vídeo, páginas, downloads) NÃO passa pelo ESP32.
```

Para a rede toda usar o ESP32, configura-se o **DNS do DHCP do roteador** para o IP dele
(veja [docs/roteador.md](docs/roteador.md)). Detalhes internos em [docs/arquitetura.md](docs/arquitetura.md).

## O que você precisa

| Item | Detalhe |
|---|---|
| Placa | Qualquer **ESP32** com **4 MB de flash** (testado em ESP32 DevKit com chip ESP32-D0WD-V3) |
| Cabo | USB com dados (não só carga) |
| Rede | WiFi **2,4 GHz** com acesso ao roteador para alterar o DNS do DHCP |
| Software | **Só gravar:** [Python 3](https://www.python.org/downloads/) (o instalador cuida do resto). **Compilar:** [PlatformIO](https://platformio.org/) |

> Chips ESP32-S2/S3/C3 não foram testados. O projeto usa o core Arduino-ESP32 2.0.x e a partição padrão de 4 MB.

## Instalação rápida

### Opção A: pelo navegador (sem instalar nada)

Abra o **[instalador web](https://macckk.github.io/ESP_adsBlock/)** no Chrome ou Edge de um computador, com o ESP32 ligado por um cabo USB de dados, e
clique em **Conectar e instalar**. Para atualizar um aparelho já em uso, deixe **Erase device** desmarcado: WiFi,
senha, listas e histórico continuam.

### Opção B: instalador em Python (sem compilar)

Grava o firmware pré-compilado da pasta [`firmware/`](firmware/). Basta ter o Python 3 instalado.

1. Conecte o ESP32 ao PC com um cabo USB de dados.
2. Baixe o repositório (**Code → Download ZIP** ou `git clone`) e rode:

```bash
python install.py          # Windows: também dá para dar duplo clique em install.bat
```

O instalador instala o `esptool` se faltar, lista as portas seriais (identifica chips CP210x, CH340, FTDI),
confere o checksum dos binários e grava. Opções: `--port COM6`, `--baud 115200` (se a gravação falhar),
`--erase` (apaga toda a flash, inclusive WiFi e listas), `--list`.
Atualizar com o instalador **preserva** o WiFi e os dados salvos.

> O firmware em `firmware/` é compilado a partir do `src/main.cpp` deste repositório.
> Se preferir não confiar em binários, use a opção C.

### Opção C: compilar com PlatformIO

```bash
git clone https://github.com/macckk/ESP_adsBlock.git
cd ESP_adsBlock

pio run -t upload          # compila e grava (o PlatformIO acha a porta sozinho)
pio device monitor         # opcional: acompanhar a saída serial (115200)
```

Se houver mais de uma porta serial, indique a certa:

```bash
pio run -t upload --upload-port COM6            # Windows
pio run -t upload --upload-port /dev/ttyUSB0    # Linux
```

Em todas as opções, se a gravação travar em `Connecting...`, segure o botão **BOOT** da placa até começar a gravar.
Mais dicas em [docs/solucao-de-problemas.md](docs/solucao-de-problemas.md).

## Configurar o WiFi

1. Após gravar, o ESP32 cria a rede WiFi **`ADS-Block-Setup`** (sem senha).
2. Conecte nela pelo celular ou PC. O portal abre sozinho; se não abrir, acesse `http://192.168.4.1`.
3. Toque em **Configure WiFi**, escolha a sua rede, digite a senha e salve.
4. O ESP32 reinicia e conecta. O **IP** dele aparece no monitor serial e na lista de aparelhos do roteador.
5. Abra `http://adsblock.local/` (ou `http://<ip-do-esp32>/`) para ver o painel. O nome `.local` funciona no Windows 10+, macOS, iOS e na maioria dos Linux; em alguns Android use o IP.

O portal fecha após 5 minutos sem configuração e o ESP32 reinicia para tentar de novo.

**Trocar de rede depois:** ligue o ESP32 **segurando o botão BOOT (GPIO0) por 3 segundos**. Isso apaga o WiFi
salvo e abre o portal novamente. A lista de bloqueio e o histórico são preservados.

**Lista de bloqueio:** em um ESP32 novo, a lista grande (~88 mil domínios) é baixada sozinha logo após conectar.

## Colocar o roteador para usar o ESP32

1. **Reserve o IP** do ESP32 no DHCP do roteador (para ele nunca mudar).
2. Configure o **DNS primário do DHCP** do roteador com o IP do ESP32 (deixe o secundário vazio).
3. Renove o DHCP nos aparelhos (religue o WiFi) e abra o painel para ver as consultas chegando.

Passo a passo completo, com exemplo, como desfazer e armadilhas comuns (DNS seguro do Chrome, iCloud Private
Relay, antivírus): [docs/roteador.md](docs/roteador.md).

> ⚠️ Se o ESP32 for desligado, os aparelhos que usam o DNS dele ficam **sem resolver nomes**. Mantenha-o em uma
> tomada confiável e saiba como desfazer a configuração no roteador.

## Usando o painel web

Abra `http://<ip-do-esp32>/`.

![Painel no tema escuro](docs/img/painel-escuro.png)

<details><summary>Tema claro e versão para celular</summary>

![Painel no tema claro](docs/img/painel-claro.png)

<img src="docs/img/painel-celular.png" alt="Painel no celular" width="320">

</details>

> Capturas com IPs, nomes e rede fictícios; os contadores e o gráfico são **ilustrativos**.

| Área | Para que serve |
|---|---|
| Cartões do topo | Consultas, bloqueadas, cache, tamanho da lista, tempo de resposta |
| **Pausar bloqueio** | Desliga o bloqueio por 10/30 min (ou retoma na hora) |
| **Hoje, por hora** | Gráfico de consultas e bloqueios de cada hora do dia |
| **DNS de origem** | Escolhe Cloudflare/Google/Quad9; mostra se está na reserva |
| **Clientes** | Quem consulta. Use **Nomear** para dar um nome ao aparelho |
| **Últimos bloqueados** | O que foi bloqueado agora. **Liberar** adiciona o domínio aos permitidos |
| **Histórico por dia** | Resumo de cada dia; clique no dia para o detalhe; baixe em CSV |
| **Bloquear domínio** | Sua lista própria de bloqueios |
| **Domínios permitidos** | Domínios que nunca são bloqueados (nem os subdomínios) |
| **Lista grande (hosts)** | Baixar/atualizar a lista (URL editável) e ligar a atualização semanal. Leva ~40 s; o DNS continua funcionando |
| **Histórico e sistema** | Salvar agora, limpar, hora, flash livre, memória, motivo do último reinício |

Todos os endpoints HTTP estão em [docs/interface-web.md](docs/interface-web.md).

**Quando um site ou app quebrar:** abra o painel, veja **Últimos bloqueados** e clique em **Liberar** no domínio
que causou o problema.

## Limitações

- **Só DNS:** não bloqueia anúncios servidos do mesmo domínio do conteúdo (como os do YouTube).
- **DNS próprio nos aparelhos:** a mitigação de DoH (v1.1.0) cobre navegadores que resolvem o nome do provedor
  e Firefox/iCloud Private Relay. **Não** impede apps que se conectam a um **IP fixo** de DoH, VPNs e aparelhos
  com DNS fixo (ex.: `8.8.8.8`); para isso só um firewall no roteador. Mais em [docs/roteador.md](docs/roteador.md).
- **Só IPv4 no upstream e só UDP:** não há DNS sobre TCP; respostas muito grandes dependem do cliente repetir em UDP.
- **Lista grande:** limite prático de **~100 mil domínios** (as listas "extended" da StevenBlack, maiores, falham
  com "flash cheia"). A lista guarda *hashes* de 32 bits, então há uma chance mínima (da ordem de 4 em 100 mil
  consultas) de bloquear um domínio legítimo por colisão; use **Permitir** se acontecer.
- **Ponto único de falha:** ESP32 desligado = sem DNS para quem o usa (veja [docs/roteador.md](docs/roteador.md)).
- **Firmware quase cheio:** o programa ocupa ~94% da partição de aplicação (~1,3 MB). Recursos novos exigem
  otimizar ou usar outra tabela de partições.
- **Interface sem acentos:** os textos da página foram escritos sem acentuação.
- **Código-fonte único:** `src/main.cpp` (~1500 linhas) ainda não foi separado em módulos.

## Segurança e privacidade

- **Senha do painel (opcional).** Sem senha, qualquer pessoa na sua rede local pode ver e alterar as listas.
  Defina uma no portal de WiFi ou no banner do painel (usuário `admin`, 6 a 32 caracteres). Ela usa HTTP Basic
  **sem criptografia** (o painel é HTTP): protege contra curiosos e contra páginas maliciosas (POST de outra origem
  é recusado), mas não contra quem captura o tráfego da rede. Fica guardada em texto na flash (NVS), e há bloqueio
  de 1 minuto após 5 tentativas erradas. **Esqueceu a senha?** Segure **BOOT** por 3 s ao ligar: apaga a senha
  e o WiFi.
- **Nunca exponha as portas 53 ou 80 do ESP32 na internet** (redirecionamento de portas): isso criaria um
  resolvedor DNS aberto, abusável para ataques.
- **O download da lista via HTTPS confere o certificado** do servidor, com um conjunto reduzido de raízes (Let's
  Encrypt, Sectigo, DigiCert, Google, Amazon), que cobre GitHub e jsDelivr. Uma URL assinada por outra autoridade é
  recusada. URLs `http://` continuam sem proteção nenhuma.
- O encaminhamento ao DNS de origem é **UDP simples**, sem DNSSEC/DoT/DoH, com IDs de transação sequenciais.
- **Privacidade:** o ESP32 guarda, na própria flash, quais aparelhos pediram quais domínios bloqueados (últimos 50
  e os 50 mais bloqueados de cada dia, por 60 dias). Nada é enviado para fora, mas o dono da rede enxerga o
  histórico de todos os aparelhos. Avise quem usa a rede.
- Nomes de domínio recebidos são filtrados (`a-z 0-9 . - _`) antes de irem para a página ou para arquivos.

## Desempenho

Medido em um ESP32-D0WD-V3 (240 MHz), WiFi a -60 dBm:

| Operação | Tempo dentro do ESP32 |
|---|---|
| Domínio bloqueado | ~3 ms |
| Resposta do cache | ~2 ms |
| Encaminhada ao `1.1.1.1` (ida e volta) | ~30 a 60 ms |
| Atualizar a lista de 80 mil domínios | ~40 s (DNS segue funcionando) |

RAM: ~21% usada pelo programa; memória livre típica ~180 KB (mínimo ~92 KB durante a atualização da lista).

## Estrutura do repositório

```
.
├── README.md / README.en.md      Este arquivo (pt-BR e inglês)
├── install.py / install.bat / install.sh   Instalador: detecta a porta e grava o firmware
├── web/                          Instalador pelo navegador (publicado no GitHub Pages)
├── firmware/                     Binários pré-compilados + SHA256SUMS
├── platformio.ini                Configuração de build (placa, bibliotecas, sistema de arquivos)
├── src/main.cpp                  Todo o firmware
├── src/certs.h                   Certificados raiz (gerado por tools/gen_certs.py)
├── tools/dns_query.py            Ferramenta de linha de comando para testar o DNS do ESP32
├── docs/
│   ├── arquitetura.md            Como o firmware funciona por dentro
│   ├── interface-web.md          Painel e endpoints HTTP
│   ├── roteador.md               Guia de configuração do roteador
│   ├── solucao-de-problemas.md   Perguntas frequentes e erros comuns
│   └── img/                      Capturas do painel (dados fictícios) e foto da placa
├── CONTRIBUTING.md               Como contribuir
├── CHANGELOG.md                  Histórico de versões
├── .github/                      CI, publicação do instalador web e modelos de issue
└── LICENSE                       MIT
```

## Documentação

- [Arquitetura e decisões de projeto](docs/arquitetura.md)
- [Painel web e API HTTP](docs/interface-web.md)
- [Configurar o roteador](docs/roteador.md)
- [Solução de problemas](docs/solucao-de-problemas.md)
- [Como contribuir](CONTRIBUTING.md)

## Contribuindo

Contribuições são bem-vindas: correções, testes em outras placas e roteadores, tradução da interface, melhorias
de desempenho e novos recursos. Leia o [CONTRIBUTING.md](CONTRIBUTING.md). Algumas ideias estão na seção
"Ideias" de [docs/arquitetura.md](docs/arquitetura.md#ideias-e-próximos-passos).

## Licença e créditos

Distribuído sob a licença **MIT**; veja [LICENSE](LICENSE).

Construído com:
- [Arduino-ESP32](https://github.com/espressif/arduino-esp32) (LGPL-2.1) e [PlatformIO](https://platformio.org/)
- [WiFiManager](https://github.com/tzapu/WiFiManager) de tzapu (MIT)
- [StevenBlack/hosts](https://github.com/StevenBlack/hosts) (MIT): lista usada por padrão, **baixada em tempo de
  execução e não distribuída neste repositório**. Respeite a licença de qualquer lista que você usar.
- Inspirado no [Pi-hole](https://pi-hole.net/).
