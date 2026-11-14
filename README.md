# Dashboard Mantenedor de Piscinas - Grupo 8

## Qué incluye
- Dashboard web para visualizar pH y turbiedad.
- Recepción HTTP POST desde ESP32 cada 5 segundos.
- Historial de las últimas 2.000 mediciones.
- API protegida con `X-API-Key`.
- Persistencia SQLite en disco de Render.

## Publicar en Render
1. Sube esta carpeta a un repositorio GitHub.
2. En Render elige **New + > Blueprint** y conecta el repositorio.
3. Render leerá `render.yaml` y creará el servicio.
4. En Environment revisa el valor generado de `API_TOKEN`.
5. La URL pública será similar a `https://mantenedor-piscina-grupo8.onrender.com`.
6. Configura esa URL y el mismo token en el sketch `ESP32_muestreo_transmision.ino`.

Render asigna una URL HTTPS pública; normalmente no entrega una IP pública fija para acceder al dashboard.

## API
- `GET /` dashboard
- `GET /health` estado del servidor
- `GET /api/latest` última medición
- `GET /api/history?limit=120` historial
- `POST /api/measurements` recibe JSON, requiere cabecera `X-API-Key`

Ejemplo JSON:
`{"ph":7.42,"turbidity":23.5,"ph_adc":2048,"turbidity_adc":1870}`

## Importante
- Sustituye el token de ejemplo por el valor real de Render.
- Ajusta la calibración del pH y turbiedad con los valores reales de tus sensores.
- Comprueba que la salida analógica de cada módulo nunca supere 3,3 V en el ESP32.
- El plan gratuito puede suspender el servicio por inactividad; la primera conexión después de una suspensión puede tardar.


### Persistencia del plan gratuito
El plan gratuito de Render usa almacenamiento efímero: la base SQLite puede reiniciarse o perderse al reiniciar/recrear el servicio. Para conservar historiales de forma permanente, configura un disco persistente o una base de datos administrada en un plan compatible.
