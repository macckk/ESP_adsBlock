# Arquitetura

Este documento descreve como o firmware funciona por dentro, por que foi feito assim e quais são os limites.
Todo o código está em [`src/main.cpp`](../src/main.cpp).

## Sumário

- [Visão geral](#visão-geral)
- [Tarefas (threads) e núcleos](#tarefas-threads-e-núcleos)
- [Caminho de uma consulta DNS](#caminho-de-uma-consulta-dns)
- [Decisão de bloqueio](#decisão-de-bloqueio)
- [Lista grande na flash](#lista-grande-na-flash)
- [Atualização da lista em 3 etapas](#atualização-da-lista-em-3-etapas)
- [Cache e encaminhamento assíncrono](#cache-e-encaminhamento-assíncrono)
- [Clientes e nomes](#clientes-e-nomes)
- [Histórico por dia](#histórico-por-dia)
- [Arquivos na flash](#arquivos-na-flash)
- [Concorrência](#concorrência)
- [Memória e flash: orçamento](#memória-e-flash-orçamento)
- [Painel web](#painel-web)
- [Constantes ajustáveis](#constantes-ajustáveis)
- [Lições aprendidas](#lições-aprendidas)
- [Nome mDNS, atualização automática e CI](#nome-mdns-atualização-automática-e-ci)
- [Ideias e próximos passos](#ideias-e-próximos-passos)

## Visão geral

```
                    ┌────────────────────────── ESP32 ──────────────────────────┐
  clientes UDP/53 ─►│ dnsTask (núcleo 0)                                          │
                    │   parse → contagem → decisão → [bloqueia | cache | upstream]│─► 1.1.1.1:53
                    │                                                             │
  navegador :80 ───►│ loop() (núcleo 1): servidor web, nomes (mDNS), NTP/histórico│
                    │ buildTask (núcleo 1, só durante a atualização da lista)      │─► HTTPS (lista)
                    │                                                             │
                    │ RAM: listas pequenas, cache, clientes, dia atual            │
                    │ Flash (LittleFS): lista grande, listas do usuário, histórico│
                    └─────────────────────────────────────────────────────────────┘
```

Bibliotecas: Arduino-ESP32 2.0.x, [WiFiManager](https://github.com/tzapu/WiFiManager) (portal de WiFi),
`WebServer` (painel), `LittleFS`, `HTTPClient` + `WiFiClientSecure` (download da lista), `WiFiUDP`.

## Tarefas (threads) e núcleos

| Tarefa | Núcleo | O que faz |
|---|---|---|
| `dnsTask` | 0 | Recebe consultas UDP, decide, responde e encaminha. Só ela mexe nos sockets do servidor DNS. |
| `loopTask` (`loop()`) | 1 | Serve a página web, descobre nomes de aparelhos, troca o dia, salva o estado periodicamente, reconecta o WiFi. |
| `buildTask` | 1 | Existe só durante a atualização da lista grande (criada pelo botão da página, pela atualização semanal ou no primeiro boot sem lista). |

O WiFi usa o outro conjunto de tarefas do sistema. `WiFi.setSleep(false)` desliga o *modem sleep*, que pode
acrescentar dezenas de milissegundos (até ~100 ms) de latência a respostas de um aparelho que fica o tempo todo
ligado como servidor.

## Caminho de uma consulta DNS

`dnsTask` executa em laço:

1. `pollUpstream()` — entrega respostas que chegaram do DNS de origem aos clientes que esperavam.
2. `udp.parsePacket()` — lê uma consulta (≤ 512 bytes).
3. `parseQuestion()` — extrai o nome e o tipo. O nome é **normalizado para minúsculas** e qualquer caractere fora de
   `a-z 0-9 - _` (além do `.` separador) vira `_`, porque o nome vai para a página web e para arquivos.
4. Contabiliza: `noteClient()` (tabela de clientes) e `dayNote()` (resumo do dia).
5. `isBlocked(nome)`:
   - **bloqueado** → `answerBlocked()` responde na hora;
   - **não bloqueado** → procura no cache; se não achar, `forward()` envia ao DNS de origem.

**Resposta de bloqueio** (`answerBlocked`): copia a pergunta, marca `QR=1, RD=1, RA=1, RCODE=NOERROR` e:

| Tipo consultado | Resposta |
|---|---|
| `A` | `0.0.0.0`, TTL 60 |
| `AAAA` | `::`, TTL 60 |
| qualquer outro (TXT, MX, HTTPS/SVCB…) | NOERROR sem resposta |

**Mitigação de DoH** (v1.1.0). Dois mecanismos, ambos no `dnsTask`:

- Os nomes de provedores de DoH (`dns.google`, `cloudflare-dns.com`, `dns.quad9.net`…) estão em `DEFAULT_BLOCKLIST`
  e seguem a regra normal (sufixo, **a lista de permitidos vence**). Sem resolver o nome, navegadores costumam voltar ao DNS da rede.
- `DOH_CANARY` (`use-application-dns.net`, `mask.icloud.com`, `mask-h2.icloud.com`) recebe **NXDOMAIN** (`RCODE=3`) para qualquer
  tipo, antes de consultar as listas. É o sinal que o Firefox e o iCloud Private Relay usam para desligar o recurso na rede.

Limite: um app que abre HTTPS direto para um **IP** de DoH nunca pergunta o nome ao ESP32; só um firewall no roteador impede isso.

Não há suporte a **DNS sobre TCP**: só UDP.

## Decisão de bloqueio

`isBlocked(nome)` percorre o nome e **todos os seus sufixos**. Para `a.b.exemplo.com` testa
`a.b.exemplo.com`, `b.exemplo.com`, `exemplo.com` e `com`. Ordem de prioridade:

1. **Permitidos** (`allowSet`, RAM): se o nome ou *qualquer* sufixo estiver aqui, **não bloqueia** (vence tudo).
2. **Lista pequena** (`blocklist`, RAM): ~90 domínios embutidos + a lista própria do usuário. Se algum sufixo
   estiver aqui, bloqueia.
3. **Lista grande** (flash, ver abaixo): se o hash de algum sufixo estiver lá, bloqueia.

Por isso bloquear `exemplo.com` bloqueia todos os subdomínios, e permitir `exemplo.com` libera todos eles.

## Lista grande na flash

Uma lista de 80 mil domínios, com os textos, passaria de 2 MB e não caberia na RAM nem na flash disponível. A solução
é guardar só um **hash de 32 bits (FNV-1a)** de cada domínio:

- Arquivo `/big.bin`: array de `uint32_t` **ordenado**, sem repetidos (~4 bytes por domínio; ~320 KB para 80 mil).
- **Índice esparso na RAM** (`bigIdx`): 1 hash a cada 64 (`IDX_STEP`). Para consultar:
  1. busca binária no índice (RAM) para achar o bloco de 64 hashes onde o valor estaria;
  2. **uma única leitura de flash** (≤ 256 bytes) e varredura linear no bloco.
- Um **cache direto de 64 posições** guarda os últimos resultados da busca em flash.

Antes do índice, a busca binária direta na flash fazia ~17 leituras por sufixo testado; hoje é uma só.

**Colisões:** com hashes de 32 bits e ~80 mil entradas, a chance de um domínio não listado coincidir com algum hash
é da ordem de 2×10⁻⁵ por sufixo testado (≈ 4 em 100 mil consultas). A **lista de permitidos** resolve qualquer caso
que aconteça. Os hashes não permitem recuperar os nomes: a lista grande não pode ser exibida, só consultada.

## Atualização da lista em 3 etapas

A atualização (`buildTask`) foi redesenhada para usar pouca RAM, porque a conexão TLS já consome ~45 KB e o ESP32
tem ~180 KB livres. Ela precisa **ordenar** milhares de hashes sem ter memória para todos.

```
 1) DOWNLOAD (uma vez)         2) ORDENAR em blocos           3) JUNTAR
 HTTPS ──► hashes crus  ───►  lê 12.000 hashes (48 KB),  ───► mescla os blocos lendo 128 hashes
           /raw.bin           ordena na RAM, grava em          de cada um por vez, descarta
                              /runs.bin (bloco a bloco)        repetidos ──► /big.tmp
                                                                          ──► renomeia p/ /big.bin
```

- A etapa 1 não segura nada na RAM além de buffers de 1 KB: lê o fluxo HTTP em pedaços, separa as linhas, calcula o
  hash e grava de 256 em 256.
- A etapa 2 só roda **depois** que a conexão TLS foi encerrada, então tem a RAM livre para os blocos de 48 KB.
- A etapa 3 usa um buffer por bloco (até 64 blocos × 128 hashes × 4 bytes = 32 KB) e uma varredura linear
  para achar o menor valor a cada passo.
- O arquivo antigo (`/big.bin`) só é trocado no final; se algo falhar no meio, a lista antiga continua válida.
- O DNS continua funcionando durante todo o processo (a troca final fecha e reabre o arquivo sob `bigMtx`).

**Espaço necessário em flash:** o pico é `big.bin` antigo + `raw.bin` + `runs.bin` ≈ 3 × (4 bytes × nº de domínios).
Com 80 mil domínios são ~960 KB de 1408 KB. Por isso o limite prático é de **~100 mil domínios** e o histórico é
podado para manter pelo menos 700 KB livres.

**Linhas aceitas:** formato *hosts* (`0.0.0.0 dominio` ou `127.0.0.1 dominio`) ou apenas `dominio`, uma por linha.
Comentários (`#`) e linhas inválidas são ignorados; o domínio precisa ter ≥ 4 caracteres e conter um `.`.

**TLS:** o certificado do servidor é validado (`setCACert`) contra as raízes de `src/certs.h`, gerado por
`tools/gen_certs.py` a partir do `certifi`. São só as autoridades mais comuns nos hospedeiros de listas (~15 KB de
flash), e não o conjunto completo da Mozilla. Ver [Segurança](../README.md#segurança-e-privacidade).

**Primeiro boot:** sem `/big.bin`, o download começa sozinho ~15 s após ligar; se falhar, tenta de novo a cada 15 min.

## Cache e encaminhamento assíncrono

Antes, cada consulta encaminhada bloqueava a tarefa até a resposta (ou 2 s), então uma rajada de consultas
simultâneas perdia metade dos pacotes. Hoje:

- **Tabela de pendentes** (`pend[48]`): ao encaminhar, o ESP32 troca o *ID* da consulta por um ID próprio
  sequencial, guarda `{id novo, id original, IP/porta do cliente, hora, chave de cache}` e **continua atendendo
  outras consultas**. Quando a resposta chega (`pollUpstream`), restaura o ID original e entrega ao cliente.
  Entradas com mais de 2 s (`UPSTREAM_TIMEOUT_MS`) são reaproveitadas; se a tabela encher, a consulta é descartada
  e o cliente repete.
- **Cache de respostas** (`dcache[48]`, `CACHE_MS = 60 s`): guarda a resposta crua (≤ 512 bytes) só para respostas
  `NOERROR` com pelo menos uma resposta. Ao servir, troca o ID pelo do cliente. **Não respeita o TTL do registro**
  (usa 60 s fixos) e **não guarda respostas negativas** (NXDOMAIN).
- O **DNS de origem** é um de três provedores (`UP_PRESETS`: Cloudflare, Google, Quad9, cada um com principal e reserva), escolhido no painel
  e guardado na NVS (`up`). `checkUpstream()` (a cada 500 ms, no `dnsTask`) conta consultas pendentes que estouraram `UPSTREAM_TIMEOUT_MS`;
  **4 seguidas sem nenhuma resposta** trocam `upIdx` (principal ↔ reserva) e, depois de 5 min na reserva, volta-se ao principal. Qualquer resposta zera a contagem.
- **Pausa:** `pauseUntil` (`millis()`) faz o `dnsTask` pular `isBlocked` e o NXDOMAIN dos canários; o `loop()` zera o valor ao vencer
  (a comparação é com sinal de 32 bits, então um valor velho voltaria a valer após ~25 dias de uptime).

O cache só é consultado para domínios **não bloqueados**; alterar as listas vale imediatamente.

## Clientes e nomes

- Tabela `clients[40]`: IP, consultas, bloqueios, último contato, apelido (dado pelo usuário) e nome automático.
  Quando enche, descarta o mais antigo **sem apelido**.
- **Nome automático** (`ptrLookup`, executado em `loop()`, um aparelho por vez, a cada 3 s): primeiro pergunta ao
  roteador (consulta PTR); se não souber, pergunta ao **próprio aparelho por mDNS** (UDP 5353 unicast). Nomes só com
  dígitos são descartados (alguns roteadores devolvem o próprio IP). Tenta de novo a cada 10 min se falhar.
  Funciona bem com Windows, Apple e vários Android; outros aparelhos ficam como "sem nome" até você nomear.
- O **apelido** sempre tem prioridade sobre o nome automático.

## Histórico por dia

O ESP32 não tem relógio próprio; o horário vem do **NTP** (`pool.ntp.org`, `time.google.com`, fuso fixo UTC−3). Sem
hora, o histórico fica parado ("aguardando NTP").

**Em RAM** (`DayStat day`, ~7,5 KB): total/bloqueadas do dia, até **24 aparelhos** (consultas e bloqueios) e os **150
domínios** mais bloqueados, mantidos pelo algoritmo *space-saving* (aproximado: um domínio novo substitui o menos
frequente e herda `contagem + 1`). Ao gravar, só os **50** mais frequentes vão para o arquivo.

**Na flash:** um arquivo por dia, `/hist/AAAAMMDD.txt`, em texto:

```
D 20261208            ← data
T 1523 407            ← total de consultas, bloqueadas
C 3232235787 912 301  ← aparelho: IP (inteiro de 32 bits), consultas, bloqueios
H 12 3 40 9 ...       ← 24 pares (consultas, bloqueadas), um por hora local (0h a 23h)
B 120 ads.exemplo.com ← domínio bloqueado: vezes, nome
```

Um arquivo de dia ocupa ~2 a 3 KB. O resumo é gravado a cada 10 minutos (só se mudou), na troca de dia e ao tocar
**Salvar agora**. A troca de dia é detectada em `loop()` (a cada 5 s).

**Poda** (`pruneHist`): ao carregar um dia e na virada, apaga os dias mais antigos se houver mais de `HIST_DAYS`
(60) ou se a flash livre estiver abaixo de `HIST_MIN_FREE` (700 KB).

Perdas possíveis: ao reiniciar, até 10 minutos de contagem; consultas antes da sincronização do NTP não são contadas.

## Arquivos na flash

Sistema de arquivos **LittleFS**, partição de 1408 KB (tabela de partições padrão `default.csv` de 4 MB).

| Arquivo | Conteúdo | Quando muda |
|---|---|---|
| `/big.bin` | Lista grande (hashes ordenados) | Atualização da lista |
| `/blocklist.txt` | Seus domínios bloqueados (um por linha) | Bloquear/remover pela web |
| `/allow.txt` | Seus domínios permitidos | Permitir/remover pela web |
| `/url.txt` | URL da lista grande | Ao atualizar |
| `/recent.txt` | Últimos 50 bloqueados (nome, vezes, IP) | A cada 10 min / Salvar |
| `/clients.txt` | Clientes: IP, consultas, bloqueios, apelido, nome | A cada 10 min / Salvar |
| `/hist/AAAAMMDD.txt` | Resumo de cada dia | A cada 10 min / virada do dia |
| `/raw.bin`, `/runs.bin`, `/big.tmp` | Temporários da atualização | Só durante a atualização |

Dados do WiFi ficam no NVS (gerenciado pelo WiFiManager/ESP-IDF), fora do LittleFS.

**Desgaste da flash:** as gravações são raras (a cada 10 min, e só se houve mudança) e o LittleFS faz *wear leveling*;
o desgaste esperado é desprezível.

## Concorrência

Há duas tarefas principais acessando os mesmos dados, então:

| Mutex | Protege |
|---|---|
| `listMtx` | `blocklist`, `allowSet`, `customList`, `allowList`, `clients`, `lastBlocked`, `day` |
| `bigMtx` | arquivo `/big.bin` aberto e o índice `bigIdx` |

Regras seguidas:
- Nunca segurar um mutex durante **E/S de rede** (a página web tira uma *cópia* dos dados sob o mutex e depois
  monta e envia a resposta em pedaços).
- Nunca aninhar `listMtx` e `bigMtx` (as consultas na RAM e na flash são feitas em sequência).
- Textos compartilhados entre tarefas não podem usar `String` (realoca memória): o status da atualização usa um
  buffer fixo (`StatusText`).
- `LittleFS.usedBytes()` percorre o sistema de arquivos; não é chamado durante a atualização da lista.

## Memória e flash: orçamento

| Recurso | Uso |
|---|---|
| Firmware | ~1,12 MB de 1,25 MB (**~90%** da partição de aplicação) |
| RAM estática | ~68 KB (21%) |
| RAM livre típica | ~180 KB; mínimo ~92 KB durante a atualização |
| Flash de dados | 1408 KB: lista grande ~320 KB, histórico ≤ ~200 KB, pico de atualização +640 KB |

Consumos relevantes de RAM: conexão TLS (~45 KB), cache de respostas (até 24 KB), tabela de clientes (~3 KB),
resumo do dia (~7,5 KB), buffers de bloco na atualização (48 KB na etapa 2).

## Painel web

A página é montada em `handleRoot()` e enviada com *chunked transfer* (`CONTENT_LENGTH_UNKNOWN` +
`sendContent`), em pedaços de ~1,2 KB, para não alocar uma `String` gigante. O CSS fica em memória de programa
(`PAGE_CSS`). Descrição das áreas e endpoints em [interface-web.md](interface-web.md).

Detalhes de interface: layout em duas colunas que vira uma coluna abaixo de 900 px (com `display: contents` e `order`
para reordenar as seções no celular); tema claro/escuro por variáveis CSS, com escolha guardada no `localStorage`; relógio
no topo atualizado por JavaScript a partir da hora do ESP32.

## Constantes ajustáveis

Alterar exige recompilar e regravar.

| Constante | Onde | Padrão | Efeito |
|---|---|---|---|
| `UP_PRESETS` | topo | Cloudflare | Provedores de DNS de origem oferecidos no painel (principal + reserva) |
| `UPSTREAM_TIMEOUT_MS` | topo | 2000 | Tempo até reaproveitar uma consulta pendente |
| `DEFAULT_BLOCKLIST` | topo | ~90 domínios | Lista embutida |
| `RESET_PIN` | topo | 0 (BOOT) | Botão que apaga o WiFi ao ligar |
| `MAX_RECENT` | topo | 50 | Quantos "últimos bloqueados" guardar |
| `IDX_STEP` | lista grande | 64 | Densidade do índice na RAM |
| `RUN`, `B` | `buildTask` | 12000, 128 | Tamanho dos blocos na ordenação/junção |
| `CACHE_MS` | cache | 60000 | Validade do cache de respostas |
| `TZ_SEC` | histórico | −10800 | Fuso horário (UTC−3) |
| `HIST_DAYS` | histórico | 60 | Dias guardados |
| `HIST_MIN_FREE` | histórico | 700 KB | Flash livre mínima antes de podar |
| `SAVE_EVERY_MS` | estado | 10 min | Intervalo de gravação |
| Nome do portal | `setup()` | `ADS-Block-Setup` | SSID do portal de configuração |

## Lições aprendidas

Registradas aqui porque são fáceis de repetir:

- **Colisão de nome com o Arduino:** uma `struct Client` conflitou com a classe `Client` do Arduino; a tabela de
  clientes se chama `DnsClient`.
- **Memória na atualização da lista:** a versão inicial baixava a lista 12 vezes e reservava 64 KB de RAM junto da
  conexão TLS. O ESP32 ficava sem memória para os buffers de rede (respostas DNS e páginas falhavam com
  `could not send data`) e chegava a reiniciar. A solução foi baixar uma vez e ordenar a partir da flash.
- **`String` compartilhada entre tarefas:** a troca do texto de status no meio da leitura pela página causava corrupção.
  Use buffers fixos para dados lidos e escritos por tarefas diferentes.
- **Antivírus no PC de teste:** alguns antivírus respondem consultas DNS por conta própria antes de elas chegarem ao
  ESP32, o que distorce testes feitos a partir do PC. Teste a partir de um celular ou use o contador de consultas
  do painel. Veja [solução de problemas](solucao-de-problemas.md).
- **Sleep do WiFi:** deixe desligado (`setSleep(false)`) em um servidor; o modo padrão economiza energia à custa de latência.
- **Meça dentro do ESP32:** o painel mostra o tempo de processamento medido no próprio chip. Medidas feitas a partir
  de um PC misturam a latência do WiFi e do antivírus e enganam.

## Senha do painel

`authOK()` roda antes de cada rota (`guard()` embrulha os handlers). Sem senha em NVS (`Preferences`, namespace `adsb`, chave `pw`),
só vale a checagem de origem; com senha, usa `WebServer::authenticate("admin", senha)` (Basic). Em POST, `Origin` precisa terminar
em `//<Host>` (defesa de CSRF). Após 5 falhas com cabeçalho `Authorization` há bloqueio de 60 s (429); cada falha atrasa 500 ms.
A senha entra pelo `WiFiManagerParameter` do portal (só aparece quando o portal abre), por `POST /setpw`, e é apagada com o WiFi
(BOOT por 3 s ao ligar). Está em texto na NVS: quem tem acesso físico já pode regravar o chip.

## Nome mDNS, atualização automática e CI

- `MDNS.begin("adsblock")` anuncia `adsblock.local` e o serviço HTTP. Dois ESP32 na mesma rede brigariam pelo nome (o nome é fixo no código).
- `autoUpdateTick()` (no `loop()`, a cada 30 s): se ligada (`au` na NVS), entre 4h e 4h59 locais, com a última automática (`la`) há mais de 6,5 dias
  e heap livre ≥ 90 KB, inicia o mesmo `buildTask` da atualização manual. Falhando, adianta o relógio para tentar de novo no dia seguinte.
- `.github/workflows/build.yml` compila com PlatformIO a cada push/PR.

## Ideias e próximos passos

Nada disto está implementado; são pontos de partida para contribuições.

- **DoT/DoH** para o DNS de origem (hoje o encaminhamento é UDP simples).
- HTTPS no painel (a senha hoje trafega em HTTP Basic) e senha com hash.
- Separar `main.cpp` em módulos (`dns`, `lists`, `history`, `web`) e adicionar testes automatizados do analisador
  de DNS e do formato dos arquivos.
- **OTA** (atualização do firmware pelo WiFi) e tabela de partições que acomode firmware maior.
- Interface com acentuação e **internacionalização** (pt-BR/en).
- Lista de permitidos/bloqueados **por aparelho**; agendamento (ex.: bloqueio extra à noite).
- Suporte a **DNS sobre TCP**, cache que respeite o TTL e cache negativo.
- Suporte e testes em ESP32-S2/S3/C3.
- Exportar o histórico/estatísticas em um formato para Grafana/Prometheus.
