# Como contribuir

Obrigado pelo interesse! Este é um projeto aberto e todo tipo de ajuda é bem-vinda: correção de bugs, testes em
outras placas e roteadores, guias para outras marcas de roteador, tradução, documentação e novos recursos.

## Sumário

- [Formas de ajudar](#formas-de-ajudar)
- [Ambiente de desenvolvimento](#ambiente-de-desenvolvimento)
- [Organização do código](#organização-do-código)
- [Testando suas mudanças](#testando-suas-mudanças)
- [Estilo e convenções](#estilo-e-convenções)
- [Cuidados específicos do ESP32](#cuidados-específicos-do-esp32)
- [Enviando um pull request](#enviando-um-pull-request)
- [Reportando problemas](#reportando-problemas)
- [Segurança](#segurança)

## Formas de ajudar

- **Testar** em outras placas ESP32 e outros roteadores e relatar o resultado.
- **Escrever guias** de roteador para outras marcas em [docs/roteador.md](docs/roteador.md).
- **Corrigir bugs** (veja as *issues* abertas) e **melhorar a documentação**.
- Pegar algo da lista de [ideias](docs/arquitetura.md#ideias-e-próximos-passos): DoT/DoH, OTA,
  internacionalização, módulos, testes automatizados…

Para mudanças grandes, abra primeiro uma *issue* descrevendo a proposta, para alinhar antes de você investir tempo.

## Ambiente de desenvolvimento

1. Instale o [PlatformIO](https://platformio.org/) (extensão do VS Code ou `pip install platformio`).
2. Clone o repositório e compile:

   ```bash
   pio run                 # compila
   pio run -t upload       # compila e grava na placa conectada
   pio device monitor      # saída serial, 115200
   ```
3. Ferramentas usadas: Arduino-ESP32 2.0.x (via `platform = espressif32@^6.13.0`) e a biblioteca WiFiManager
   (instalada automaticamente pelo `lib_deps`).

Pinar versões é intencional, para o build ser reproduzível. Se atualizar a plataforma/bibliotecas, teste tudo de novo.

## Organização do código

Hoje o firmware é um arquivo só, [`src/main.cpp`](src/main.cpp), dividido por seções com comentários:

| Seção | O que contém |
|---|---|
| Topo | Constantes, lista embutida (`DEFAULT_BLOCKLIST`), variáveis globais |
| Listas e clientes | Listas do usuário, tabela de clientes, nomes (PTR/mDNS), gravação/leitura do estado |
| Lista grande | Hash, índice, consulta em flash, `buildTask` (atualização em 3 etapas) |
| DNS | `parseQuestion`, `isBlocked`, `answerBlocked`, cache, encaminhamento, `dnsTask` |
| Histórico | Resumo por dia (RAM e flash), poda |
| Web | CSS, `handleRoot` e demais *handlers* |
| `setup()` / `loop()` | Inicialização e tarefas periódicas |

Veja o funcionamento detalhado em [docs/arquitetura.md](docs/arquitetura.md). **Separar o arquivo em módulos é uma
contribuição muito bem-vinda**, mas faça em um PR dedicado, sem misturar com mudanças de comportamento.

## Testando suas mudanças

Ainda não há testes automatizados (uma boa contribuição!). Antes de abrir um PR, teste **no hardware**:

**1. Compila sem erros novos**

```bash
pio run
```

**2. Bloqueio e encaminhamento funcionam**

```bash
python tools/dns_query.py <ip-do-esp32> ads.doubleclick.net   # deve dizer BLOQUEADO
python tools/dns_query.py <ip-do-esp32> github.com            # deve resolver
python tools/dns_query.py <ip-do-esp32> x.criteo.com AAAA     # deve responder ::
```

Cuidado: antivírus no PC podem responder DNS por conta própria. Confirme que o **contador de consultas do painel
sobe** e prefira testar a partir de um celular. Veja
[solução de problemas](docs/solucao-de-problemas.md#o-teste-com-nslookup-mostra-ip-real-para-um-domínio-que-deveria-estar-bloqueado).

**3. Se você mexeu em algo sensível, teste especificamente:**

| Você mexeu em… | Teste |
|---|---|
| Atualização da lista grande | Atualize a lista **enquanto** abre o painel a cada poucos segundos e faz consultas DNS; o ESP32 **não pode reiniciar** nem perder consultas. Confira "Último reinício" e "memória livre mínima" no painel |
| Cache/encaminhamento | Rajada de ~30 consultas simultâneas sem perdas relevantes |
| Histórico | Reinicie o ESP32 e confira se o dia continua; teste a virada de dia se possível |
| Painel/CSS | Veja em tela larga, em ~390 px e ~360 px de largura, nos temas claro e escuro |
| Alocação de memória | Observe a memória livre mínima; ela não deve cair muito em relação à versão anterior |

**4. Meça dentro do ESP32**, não só pelo PC: o painel mostra o tempo médio de bloqueio e de encaminhamento.

## Estilo e convenções

- C++ no estilo Arduino, funções `static` em um único arquivo por enquanto; indentação de 2 espaços.
- **Comentários e textos do código em português**, explicando o *porquê* (o *o quê* o código já diz).
- Textos da interface web: hoje sem acentos; se for adicionar acentuação ou i18n, faça de forma consistente na página inteira
  (e garanta `charset=utf-8`, que já é enviado).
- Constantes ajustáveis ficam no topo ou perto do código que as usa e estão listadas em
  [docs/arquitetura.md](docs/arquitetura.md#constantes-ajustáveis); atualize a tabela se mudar uma.
- **Documentação junto com o código:** se mudar comportamento, endpoint, arquivo na flash ou constante, atualize os
  documentos em `docs/` e o README no mesmo PR.
- Commits pequenos e com mensagem clara (o quê e por quê).

## Cuidados específicos do ESP32

Foram aprendidos na prática (veja [lições aprendidas](docs/arquitetura.md#lições-aprendidas)):

- **Memória é escassa** (~180 KB livres; a conexão TLS usa ~45 KB). Evite alocações grandes e contíguas; cuidado com
  `String` em laços; prefira buffers fixos.
- **Não compartilhe `String` entre tarefas.** Use buffers fixos ou proteja com mutex e copie.
- **Nunca segure um mutex durante E/S de rede** e não aninhe `listMtx` com `bigMtx`.
- **Nomes de domínio vêm da rede:** sempre trate como não confiáveis (já são filtrados em `parseQuestion`); escape
  qualquer coisa que vá para HTML.
- **Espaço em flash é contado:** a atualização da lista precisa de ~640 KB livres de pico; o firmware está perto do
  limite da partição de aplicação. Confira o `Flash:` impresso ao compilar e informe no PR se aumentou.
- **Evite escrever na flash em laços ou a cada consulta.** As gravações periódicas são de 10 em 10 minutos, de propósito.
- Cuidado com nomes que colidem com o Arduino (`Client`, `Server`, `Stream`…).

## Enviando um pull request

1. Faça um *fork* e crie uma branch descritiva (`fix-cache-ttl`, `docs-roteador-tplink`…).
2. Faça suas mudanças seguindo as convenções acima e testando no hardware.
3. No PR, descreva **o que mudou e por quê**, **como testou** (placa, roteador) e o uso de flash/RAM, se mudou.
4. Responda às revisões; PRs pequenos e focados são revisados mais rápido.

Ao enviar uma contribuição, você concorda que ela seja distribuída sob a licença do projeto ([MIT](LICENSE)).

## Reportando problemas

Use as *issues*. Antes, veja [docs/solucao-de-problemas.md](docs/solucao-de-problemas.md), que lista o que informar
([Como reportar um problema](docs/solucao-de-problemas.md#como-reportar-um-problema)). **Não cole IPs, MACs, nomes de
aparelhos ou do seu WiFi** que você não queira tornar públicos.

## Segurança

Se encontrar uma vulnerabilidade (por exemplo, no analisador de pacotes DNS ou no painel web), **não abra uma issue
pública**; avise o mantenedor de forma privada (use a função de relato privado de vulnerabilidades do GitHub, se
estiver habilitada, ou o contato do perfil do mantenedor). Limitações já conhecidas (senha só por HTTP Basic, TLS sem
validação de certificado, DNS sem DNSSEC) estão documentadas no [README](README.md#segurança-e-privacidade).

O GitHub Actions compila o firmware a cada push e pull request (`.github/workflows/build.yml`); um PR precisa passar nessa compilação.

## Atualizando o firmware pré-compilado

Quando uma mudança em `src/` for entrar numa versão, recompile (`pio run`) e atualize a pasta `firmware/`:

```bash
cp .pio/build/esp32dev/{bootloader,partitions,firmware}.bin firmware/
cd firmware && sha256sum *.bin > SHA256SUMS
```

(`boot_app0.bin` vem do pacote `framework-arduinoespressif32/tools/partitions/` e só muda com o core.)
O `install.py` confere esses checksums antes de gravar.
