# 📶 Analisador de Wi-Fi com ESP32-S3

Ferramenta para analisar e melhorar o Wi-Fi de casa: mede a força do sinal ao vivo, mostra a ocupação dos canais 2.4 GHz, recomenda o melhor canal para o router e cria um mapa de cobertura divisão a divisão.

## Funcionalidades
- **Sinal ao vivo (RSSI)** da rede ligada, com média para suavizar as variações
- **LEDs de qualidade:** 🟢 bom (≥ -60 dBm) · 🔵 médio (≥ -72) · 🔴 fraco · 🔴 a piscar = muito fraco
- **Modo caça-sinal:** o buzzer apita mais depressa quanto mais forte o sinal
- **Análise de canais 2.4 GHz:**
  - Scan assíncrono das redes à volta, de 20 em 20 s
  - Cálculo da interferência por canal, com a sobreposição de canais adjacentes (±4 canais)
  - Recomendação do melhor canal entre 1, 6 e 11 (os que não se sobrepõem), excluindo o próprio router
- **Mapa de cobertura:** guarda o sinal em cada divisão (pelo botão ou pela página web) e exporta para CSV no microSD
- **Página web para telemóvel** com atualização ao vivo (JSON + JavaScript)

## Resultados reais em casa
**Canais:** os canais 1 a 8 estavam ocupados por redes vizinhas com sinal forte (≈ -62 dBm no canal 4). O router, em canal automático, alternava entre o 7 e o 9. O analisador recomendou o **canal 11**, onde as redes vizinhas chegavam a apenas -92 dBm.

**Cobertura:**
| Local | Sinal | Qualidade |
|---|---|---|
| Quarto | -51 dBm | Muito bom |
| Cozinha | -54 dBm | Muito bom |
| Sala | -71 dBm | Razoável |

## Hardware
| Componente | Ligação |
|---|---|
| ESP32-S3 WROOM (Freenove) | — |
| LED verde + 220 Ω | GPIO 42 |
| LED azul + 220 Ω | GPIO 47 |
| LED vermelho + 220 Ω | GPIO 41 |
| Buzzer passivo + transístor S8050 + 1 kΩ | GPIO 19 |
| Botão (clique = guardar ponto · longo = som) | GPIO 3 |
| Cartão microSD | Ranhura da placa (SDMMC) |

## Como usar
1. Cria `include/secrets.h`:
   ```cpp
   #pragma once
   #define WIFI_SSID "nome_da_rede"
   #define WIFI_PASS "password"
   ```
2. Compila e envia com o PlatformIO.
3. Abre no telemóvel o IP que aparece no Serial Monitor.
4. Liga a placa a um power bank e anda pela casa a guardar pontos.

## Limitações
- O ESP32-S3 só funciona em **2.4 GHz**; as redes de 5 GHz não são analisadas.
- O RSSI medido é o da antena da placa, que pode diferir do de um telemóvel ou portátil.

## Ferramentas
- VS Code + PlatformIO
- Framework Arduino (C++)

## O que aprendi
RSSI e escala logarítmica (dBm ↔ mW), canais 2.4 GHz e sobreposição espectral, scan Wi-Fi assíncrono, cálculo de interferência, API JSON com página dinâmica em JavaScript e registo de dados em microSD.

---
Projeto 4 da minha saga de 7 projetos com ESP32-S3.