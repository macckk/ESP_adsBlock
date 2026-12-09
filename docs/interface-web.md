# Painel web e API HTTP

O ESP32 serve um painel na porta **80**. Abra `http://<ip-do-esp32>/` em qualquer navegador da rede.

> ⚠️ A **senha é opcional** (usuário `admin`, HTTP Basic sem TLS). Sem senha, qualquer aparelho da rede local pode ver e alterar tudo.
> Com senha, todas as rotas abaixo exigem `Authorization: Basic`; um POST com cabeçalho `Origin` diferente do `Host` é recusado (403), e 5 erros seguidos bloqueiam por 1 minuto (429).
> Não exponha a porta 80 na internet. Exemplo: `curl -u admin:SENHA http://$IP/hist.csv`.

## Sumário

- [Áreas da página](#áreas-da-página)
- [Endpoints HTTP](#endpoints-http)
- [Formatos de CSV](#formatos-de-csv)
- [Exemplos com curl](#exemplos-com-curl)
- [Tema claro/escuro](#tema-claroescuro)
- [Comportamentos a saber](#comportamentos-a-saber)

## Áreas da página

### Topo
- **Título**, botão **Claro/Escuro** (logo depois do título) e **data e hora** atuais do ESP32, atualizadas a cada
  segundo. Sem hora da internet, mostra "sem hora (NTP)".
- **Card do ESP32** (alinhado à direita): modelo do chip, revisão, núcleos, frequência, **IP do DNS** (o endereço a
  configurar no roteador), flash, RAM, nome da rede WiFi e sinal (dBm), MAC, uso do firmware e temperatura interna
  (sensor do chip; aproximado, costuma marcar bem acima do ambiente).

### Cartões de resumo
Consultas e bloqueadas (com barra de %) **desde o último reinício**, respostas servidas do cache, tamanho total da
lista (RAM + lista grande) e tempos médios de processamento (bloqueio e encaminhamento).

### Clientes
Uma linha por aparelho que usou o DNS, do que mais consulta ao que menos: nome (apelido ou automático), IP, há
quanto tempo foi visto, consultas e bloqueios (com %). O campo **Nome** + **Salvar** define um apelido (até 23
caracteres: letras, números, espaço, `.`, `-`, `_`). No celular cada aparelho vira um bloco empilhado.

Os contadores são gravados na flash a cada 10 min e sobrevivem a reinícios; **Limpar** (em "Histórico e sistema") zera.

### Últimos bloqueados
Os 50 domínios bloqueados mais recentes, **sem repetição**, o mais novo primeiro. Cada item mostra quantas vezes foi
bloqueado e **qual aparelho pediu por último**. O botão **Liberar** adiciona o domínio à lista de permitidos.

### Pausar bloqueio e gráfico de hoje
Logo abaixo dos cartões: **Pausar 10 min / 30 min** (durante a pausa nada é bloqueado e o painel mostra *Retomar agora*) e o gráfico
**Hoje, por hora** (barra clara = consultas, vermelho = bloqueadas, contorno = hora atual). O gráfico só aparece depois que o relógio (NTP) sincroniza.
Pausar não limpa o cache dos aparelhos: um `0.0.0.0` já recebido pode durar até 60 s no aparelho.

### DNS de origem
Escolha entre Cloudflare (`1.1.1.1`/`1.0.0.1`), Google (`8.8.8.8`/`8.8.4.4`) e Quad9 (`9.9.9.9`/`149.112.112.112`). Se o servidor em uso não responder
a 4 consultas seguidas, o ESP32 passa para o outro (e o painel avisa); depois de 5 minutos tenta o principal de novo. A escolha é guardada na NVS.

### Histórico por dia
Tabela dos últimos 30 dias salvos (consultas, bloqueadas, %); o dia de hoje é atualizado em tempo real. Clique na data
para a **página do dia**: aparelhos (consultas e bloqueios) e os domínios mais bloqueados. Há links para baixar CSV.
Veja [como é guardado](arquitetura.md#histórico-por-dia).

### Bloquear domínio
Sua lista própria. Informe `exemplo.com` (bloqueia também os subdomínios). Cada item tem **Remover**. A lista
embutida e a lista grande **não** aparecem aqui e não podem ser removidas por este botão: para liberar um domínio delas,
use **Permitir**.

### Domínios permitidos
Nunca são bloqueados, nem os subdomínios, mesmo que estejam na lista embutida, na lista grande ou na sua lista.

### Lista grande (hosts)
Campo com a **URL** da lista (padrão: StevenBlack/hosts) e o botão **Baixar / atualizar**. A seção abre sozinha durante a
atualização (a página recarrega a cada 10 s) e em caso de erro. Dura ~40 s para 80 mil domínios e o DNS continua
funcionando. Formatos aceitos e limites em [arquitetura.md](arquitetura.md#atualização-da-lista-em-3-etapas).

### Histórico e sistema
- **Salvar agora**: grava imediatamente os contadores, a lista de últimos bloqueados e o dia corrente.
- **Limpar últimos bloqueados**: zera a lista de recentes e os contadores de clientes.
- **Apagar histórico diário**: remove todos os arquivos `/hist/*` (pede confirmação).
- Informações: hora, quantidade de dias e KB do histórico, flash livre, **motivo do último reinício** (energia,
  software, pânico, watchdog, queda de tensão), tempo ligado e memória livre (atual e mínima já vista).

## Endpoints HTTP

Os formulários da página usam estes endpoints; dá para chamá-los por script.

| Método | Caminho | Parâmetros | Efeito | Resposta |
|---|---|---|---|---|
| GET | `/` | — | Painel (HTML, *chunked*) | 200 |
| GET | `/day` | `d=AAAAMMDD` | Página de detalhe de um dia | 200 / 400 (data inválida) / 404 (sem dados) |
| GET | `/hist.csv` | — | Resumo de todos os dias (CSV) | 200 (download) |
| GET | `/day.csv` | `d=AAAAMMDD` | Detalhe de um dia (CSV) | 200 (download) / 400 / 404 |
| POST | `/add` | `d=dominio` | Adiciona à **sua** lista de bloqueio | 303 → `/` |
| POST | `/allow` | `d=dominio` | Adiciona aos **permitidos** | 303 → `/` |
| POST | `/remove` | `l=b` ou `l=a`, `d=dominio` | Remove da sua lista de bloqueio (`b`) ou dos permitidos (`a`) | 303 → `/` |
| POST | `/alias` | `ip=a.b.c.d`, `alias=texto` | Define o apelido de um aparelho | 303 → `/` |
| POST | `/update` | `url=http(s)://…` | Inicia a atualização da lista grande (se não houver outra em andamento) | 303 → `/` |
| POST | `/save` | — | Grava estado e dia corrente na flash | 303 → `/` |
| POST | `/clear` | — | Limpa últimos bloqueados e contadores de clientes | 303 → `/` |
| POST | `/clearhist` | — | Apaga o histórico diário da flash | 303 → `/` |
| POST | `/pause` | `m=0..120` (minutos; 0 retoma) | Pausa o bloqueio (e o NXDOMAIN dos canários de DoH) | 303 → `/` |
| POST | `/upstream` | `p=0..2` (0 Cloudflare, 1 Google, 2 Quad9) | Escolhe o DNS de origem e volta ao servidor principal | 303 → `/` |
| POST | `/autoupd` | `on=1` ou `on=0` | Liga/desliga a atualização semanal da lista (4h) | 303 → `/` |
| POST | `/setpw` | `pw=senha` (6–32) ou `rm=1` | Define/troca ou remove a senha do painel | 303 → `/` / 400 (tamanho inválido) |

Corpo dos POST: `application/x-www-form-urlencoded`. Domínios são validados: de 4 a 200 caracteres, só
`a-z 0-9 . - _`, com ao menos um `.`, sem começar ou terminar em `.`. Entradas inválidas são ignoradas silenciosamente
(a resposta continua sendo 303).

## Formatos de CSV

Codificação UTF-8, separador vírgula, quebra de linha `\n`. O download usa `Content-Disposition: attachment`.

**`/hist.csv`** — `historico.csv`

```csv
data,consultas,bloqueadas,percentual_bloqueio
2026-12-08,1523,407,26.7
```

**`/day.csv?d=20261208`** — `historico-20261208.csv`

```csv
tipo,item,consultas_ou_vezes,bloqueadas
aparelho,192.168.1.20,912,301
dominio,ads.exemplo.com,120,
```

Linhas `aparelho`: `item` = IP, `consultas_ou_vezes` = consultas, `bloqueadas` = bloqueios do aparelho.
Linhas `dominio`: `consultas_ou_vezes` = quantas vezes o domínio foi bloqueado (valor aproximado para os menos
frequentes; veja [arquitetura](arquitetura.md#histórico-por-dia)); a coluna `bloqueadas` fica vazia.

## Exemplos com curl

```bash
IP=192.168.1.50

# Bloquear e liberar domínios
curl -d "d=rastreador.exemplo.com" http://$IP/add
curl -d "d=site-que-quebrou.com"   http://$IP/allow
curl -d "l=b&d=rastreador.exemplo.com" http://$IP/remove

# Dar um nome a um aparelho
curl -d "ip=192.168.1.20" -d "alias=Celular da Ana" http://$IP/alias

# Atualizar a lista grande (padrão StevenBlack)
curl -d "url=https://raw.githubusercontent.com/StevenBlack/hosts/master/hosts" http://$IP/update

# Baixar o histórico
curl -o historico.csv http://$IP/hist.csv
curl -o dia.csv "http://$IP/day.csv?d=20261208"
```

Para testar o **DNS** (não a página), use [`tools/dns_query.py`](../tools/dns_query.py).

## Tema claro/escuro

O botão ao lado do título alterna o tema. Sem escolha, a página segue o tema do sistema
(`prefers-color-scheme`). A escolha fica no `localStorage` do navegador (chave `t`, valores `light`/`dark`) **por
endereço de IP**; para voltar ao automático, apague essa chave.

## Comportamentos a saber

- Os cartões de resumo e o histórico do dia usam bases diferentes: os cartões contam desde o **último reinício**;
  o histórico acumula **por dia** (e recupera o dia corrente ao reiniciar).
- Durante a atualização da lista grande a tabela "Histórico por dia" mostra só o dia de hoje e a flash livre não é
  calculada (evita conflito de acesso ao sistema de arquivos); isso volta ao normal quando a atualização termina.
- O texto da interface foi escrito **sem acentos** (limitação conhecida; veja o roteiro em
  [arquitetura.md](arquitetura.md#ideias-e-próximos-passos)).
