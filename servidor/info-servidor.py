#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
info-servidor.py — servidor do Brisa Info (tempo, notícias, câmbio, rádio e podcasts para tablets fracos). 21/12/2026.

Todo o trabalho pesado fica aqui: buscar e juntar as fontes da Internet, limpar o HTML, converter o áudio.
O tablet recebe só TEXTO pequeno (linhas separadas por TAB, UTF-8) e áudio MP3 simples (o mpg123 do tablet toca).
Só biblioteca padrão do Python + ffmpeg. Sem chave de API em nenhuma fonte.

Rotas (todas com o token: cabeçalho X-Info-Token ou ?k=):
  GET  /info/estado                     versão, cidade padrão, contadores
  GET  /info/tempo?lat=&lon=&nome=      tempo agora + hoje e 5 dias (Open-Meteo); sem lat/lon: cidade padrão
  GET  /info/cidades?q=TEXTO            busca de cidade (geocodificação do Open-Meteo)
  GET  /info/feeds                      fontes de notícias (f ID NOME)
  GET  /info/noticias?f=ID|todas&n=40   manchetes (n ID_FONTE EPOCH TÍTULO RESUMO)
       &s=ID,ID,...                     (0.2, 22/12) com f=todas: só essas fontes (as que o tablet marcou)
  GET  /info/cambio                     cotação do dia em reais (m COD NOME VALOR VAR% EPOCH)
  GET  /info/radios[?q=TEXTO]           rádios do Brasil mais ouvidas (Radio Browser) ou busca (r ID NOME LUGAR FORMATO)
  GET  /info/radio/ID                   a rádio ao vivo em MP3 96 kbit/s (ffmpeg converte qualquer formato: AAC, HLS, HTTPS)
  GET  /info/podcasts                   podcasts assinados (p ID NOME AUTOR)
  GET  /info/podcasts/busca?q=TEXTO     busca de podcasts (iTunes, sem chave) (b URL_DO_FEED NOME AUTOR)
  POST /info/podcasts                   corpo "+ URL_DO_FEED" (assina) ou "- ID" (cancela)
  GET  /info/episodios?p=ID             episódios (e ID EPOCH DURAÇÃO_S TÍTULO RESUMO PRONTO)
  GET  /info/episodio/ID?t=SEG          o episódio em MP3 mono 64 kbit/s a partir de t s (cabeçalho X-Duracao)
Os 2 episódios mais novos de cada podcast assinado são baixados e convertidos antes (pasta /dados/pod), para tocar na
hora e voltar ao ponto certo sem recodificar (MP3 CBR: posição = t × 8000 bytes).
Configuração (volume /dados): feeds.tsv (ID<TAB>NOME<TAB>URL), podcasts.tsv (ID<TAB>NOME<TAB>AUTOR<TAB>URL),
cidade.txt ("auto" = pela localização do IP do servidor, ou "lat<TAB>lon<TAB>nome").
"""
import email.utils
import hashlib
import hmac
import html
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

VERSAO = '0.2.0'
ESCUTA = os.environ.get('INFO_ESCUTA', '0.0.0.0:8099')
DADOS = os.environ.get('INFO_DADOS', '/dados')
TOKEN = os.environ.get('INFO_TOKEN', '')
POD = os.path.join(DADOS, 'pod')
UA = 'brisa-info/0.1 (+https://github.com/Brisa-OS)'
MAX_STREAMS = 6
if len(TOKEN) < 16:
    sys.exit('info-servidor: defina INFO_TOKEN (>= 16 caracteres)')
os.makedirs(POD, exist_ok=True)

FEEDS_PADRAO = [
    ('G1', 'https://g1.globo.com/rss/g1/'),
    ('Folha', 'https://feeds.folha.uol.com.br/emcimadahora/rss091.xml'),
    ('BBC Brasil', 'https://feeds.bbci.co.uk/portuguese/rss.xml'),
    ('Agência Brasil', 'https://agenciabrasil.ebc.com.br/rss/ultimasnoticias/feed.xml'),
    ('UOL', 'http://rss.uol.com.br/feed/noticias.xml'),
    ('CNN Brasil', 'https://www.cnnbrasil.com.br/feed/'),
    ('Estadão', 'https://www.estadao.com.br/arc/outboundfeeds/feeds/rss/sections/brasil/'),
    ('Poder360', 'https://www.poder360.com.br/feed/'),
    ('DW Brasil', 'https://rss.dw.com/rdf/rss-br-all'),
    ('ge', 'https://ge.globo.com/rss/ge/'),
    ('Tecnoblog', 'https://tecnoblog.net/feed/'),
    ('Canaltech', 'https://canaltech.com.br/rss/'),
    ('Olhar Digital', 'https://olhardigital.com.br/feed/'),
]
PODCASTS_PADRAO = [
    'https://feeds.megaphone.fm/JNPD6227286900',                    # NerdCast
    'https://www.spreaker.com/show/4712237/episodes/feed',          # Xadrez Verbal
    'https://anchor.fm/s/10b948e30/podcast/rss',                    # Mamilos
    'https://feeds.megaphone.fm/NEXOJORNALLTDA4928237843',          # Durma com essa
    'https://www.omnycontent.com/d/playlist/651a251e-06e1-47e0-9336-ac5a00f41628/04561b43-753d-4784-8e19-ac8b00e86411/3036d550-85b2-4301-b1e4-ac8b00e8641f/podcast.rss',  # O Assunto
]
MOEDAS = [('USD', 'Dólar'), ('EUR', 'Euro'), ('GBP', 'Libra'), ('ARS', 'Peso argentino'), ('JPY', 'Iene'),
          ('CNY', 'Yuan'), ('CAD', 'Dólar canadense'), ('CHF', 'Franco suíço'), ('AUD', 'Dólar australiano'),
          ('UYU', 'Peso uruguaio'), ('PYG', 'Guarani'), ('BTC', 'Bitcoin')]
ESTAT = {'pedidos': 0, 'streams': 0, 'inicio': time.time()}
TRAVA = threading.Lock()
STREAMS = threading.Semaphore(MAX_STREAMS)


def log(*a):
    print(time.strftime('%H:%M:%S'), *a, file=sys.stderr, flush=True)


def ident(s, n=8):
    return hashlib.sha1(s.encode()).hexdigest()[:n]


def limpa(s, n=0):
    """texto de uma linha só (sem TAB/quebra), sem HTML; corta em n caracteres"""
    s = html.unescape(re.sub(r'<[^>]+>', ' ', s or ''))
    s = re.sub(r'\s+', ' ', s).strip()
    if n and len(s) > n:
        s = s[:n].rsplit(' ', 1)[0] + '…'
    return s


def baixa(url, prazo=15, json_=False, limite=8 << 20):
    req = urllib.request.Request(url, headers={'User-Agent': UA, 'Accept-Encoding': 'identity'})
    with urllib.request.urlopen(req, timeout=prazo) as r:
        b = r.read(limite)
    return json.loads(b) if json_ else b


class Cache:
    """cache em memória com prazo; em erro devolve o último valor bom (o tablet nunca fica sem nada)"""
    def __init__(self):
        self.d = {}
        self.t = threading.Lock()

    def pega(self, chave, prazo, f):
        with self.t:
            v = self.d.get(chave)
        if v and time.time() - v[0] < prazo:
            return v[1]
        try:
            novo = f()
        except Exception as e:  # noqa: BLE001 — qualquer falha de rede/formato: usa o velho
            log('cache', chave, 'erro:', e)
            if v:
                return v[1]
            raise
        with self.t:
            self.d[chave] = (time.time(), novo)
        return novo


CACHE = Cache()


# ------------------------------------------------------------------ arquivos de configuração (/dados)
def le_tsv(nome):
    p = os.path.join(DADOS, nome)
    if not os.path.exists(p):
        return None
    with open(p, encoding='utf-8') as f:
        return [l.rstrip('\n').split('\t') for l in f if l.strip() and not l.startswith('#')]


def grava_tsv(nome, linhas, cab=''):
    p = os.path.join(DADOS, nome)
    with open(p + '.novo', 'w', encoding='utf-8') as f:
        if cab:
            f.write(cab + '\n')
        for l in linhas:
            f.write('\t'.join(l) + '\n')
    os.replace(p + '.novo', p)


def feeds():
    l = le_tsv('feeds.tsv')
    if l is None:
        l = [[ident(u), n, u] for n, u in FEEDS_PADRAO]
        grava_tsv('feeds.tsv', l, '# ID<TAB>NOME<TAB>URL do RSS/Atom (edite à vontade; ID = qualquer texto curto sem espaço)')
    return [x for x in l if len(x) >= 3]


TRAVA_POD = threading.Lock()


def podcasts():
    with TRAVA_POD:
        l = le_tsv('podcasts.tsv')
        if l is None:
            l = []
            for u in PODCASTS_PADRAO:
                try:
                    c = canal_pod(u)
                    l.append([ident(u), c['nome'], c['autor'], u])
                except Exception as e:  # noqa: BLE001
                    log('podcast padrão', u, e)
            grava_tsv('podcasts.tsv', l, '# ID<TAB>NOME<TAB>AUTOR<TAB>URL do feed')
        return [x for x in l if len(x) >= 4]


# ------------------------------------------------------------------ tempo (Open-Meteo)
def cidade_padrao():
    p = os.path.join(DADOS, 'cidade.txt')
    v = open(p, encoding='utf-8').read().strip() if os.path.exists(p) else 'auto'
    if v and v != 'auto':
        c = v.split('\t')
        if len(c) >= 3:
            return float(c[0]), float(c[1]), c[2]

    def auto():   # localização aproximada do IP público do servidor (uma vez por dia)
        j = baixa('http://ip-api.com/json/?fields=status,city,region,lat,lon', json_=True)
        if j.get('status') != 'success':
            raise ValueError('ip-api: ' + str(j))
        return j['lat'], j['lon'], '%s, %s' % (j['city'], j['region'])
    try:
        return CACHE.pega('auto', 86400, auto)
    except Exception:  # noqa: BLE001
        return -23.55, -46.63, 'São Paulo, SP'


def tempo(lat, lon, nome):
    def busca():
        q = urllib.parse.urlencode({
            'latitude': '%.4f' % lat, 'longitude': '%.4f' % lon, 'timezone': 'auto', 'forecast_days': 6,
            'current': 'temperature_2m,relative_humidity_2m,apparent_temperature,is_day,weather_code,wind_speed_10m',
            'hourly': 'temperature_2m,weather_code,precipitation_probability,is_day',
            'daily': 'weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,sunrise,sunset'})
        j = baixa('https://api.open-meteo.com/v1/forecast?' + q, json_=True)
        c, d, h = j['current'], j['daily'], j['hourly']
        o = ['cidade=%s' % limpa(nome), 'fonte=Open-Meteo', 'atualizado=%d' % time.time(),
             'agora=%.0f\t%d\t%d\t%.0f\t%.0f\t%.0f' % (c['temperature_2m'], c['weather_code'], c['is_day'],
                                                        c['relative_humidity_2m'], c['apparent_temperature'], c['wind_speed_10m'])]
        for i in range(len(d['time'])):
            o.append('d\t%s\t%.0f\t%.0f\t%d\t%d\t%s\t%s' % (
                d['time'][i], d['temperature_2m_max'][i], d['temperature_2m_min'][i], d['weather_code'][i],
                d['precipitation_probability_max'][i] or 0, d['sunrise'][i][-5:], d['sunset'][i][-5:]))
        agora = c['time'][:13]   # "2026-12-21T20"
        k = next((i for i, t in enumerate(h['time']) if t[:13] >= agora), 0)
        for i in range(k, min(k + 24, len(h['time'])), 3):   # próximas 24 h, de 3 em 3
            o.append('h\t%s\t%.0f\t%d\t%d\t%d' % (h['time'][i][11:13], h['temperature_2m'][i], h['weather_code'][i],
                                                 h['precipitation_probability'][i] or 0, h['is_day'][i]))
        return '\n'.join(o) + '\n'
    return CACHE.pega('tempo %.2f %.2f' % (lat, lon), 1200, busca)


def cidades(q):
    def busca():
        j = baixa('https://geocoding-api.open-meteo.com/v1/search?' + urllib.parse.urlencode(
            {'name': q, 'count': 10, 'language': 'pt', 'format': 'json'}), json_=True)
        o = []
        for r in j.get('results', []):
            o.append('c\t%.4f\t%.4f\t%s\t%s\t%s' % (r['latitude'], r['longitude'], limpa(r.get('name')),
                                                   limpa(r.get('admin1', '')), limpa(r.get('country', ''))))
        return '\n'.join(o) + ('\n' if o else '')
    return CACHE.pega('cid ' + q.lower(), 86400, busca)


# ------------------------------------------------------------------ RSS / Atom
def _tag(e):
    return e.tag.rsplit('}', 1)[-1].lower() if isinstance(e.tag, str) else ''


def _filho(e, *nomes):
    for c in e:
        if _tag(c) in nomes:
            return c
    return None


def _txt(e, *nomes):
    c = _filho(e, *nomes)
    return (c.text or '') if c is not None else ''


def _data(s):
    s = (s or '').strip()
    if not s:
        return 0
    try:
        return int(email.utils.parsedate_to_datetime(s).timestamp())
    except Exception:  # noqa: BLE001
        pass
    try:   # ISO 8601 (Atom, dc:date)
        from datetime import datetime
        return int(datetime.fromisoformat(s.replace('Z', '+00:00')).timestamp())
    except Exception:  # noqa: BLE001
        return 0


def le_feed(b):
    """itens de um RSS 2.0, RDF (RSS 1.0) ou Atom: dicts com titulo, resumo, data, link, audio, dur, guid"""
    raiz = ET.fromstring(b)
    canal = _filho(raiz, 'channel')
    base = canal if canal is not None else raiz
    itens = [e for e in base if _tag(e) in ('item', 'entry')] or [e for e in raiz.iter() if _tag(e) in ('item', 'entry')]
    out = []
    for e in itens:
        link = _txt(e, 'link')
        if not link:
            l = _filho(e, 'link')
            link = l.get('href', '') if l is not None else ''
        audio = ''
        enc = _filho(e, 'enclosure')
        if enc is not None and (enc.get('type', '').startswith('audio') or enc.get('url', '').split('?')[0].endswith(('.mp3', '.m4a', '.ogg', '.opus'))):
            audio = enc.get('url', '')
        dur = _txt(e, 'duration').strip()
        ds = 0
        if dur:
            try:
                p = [int(float(x)) for x in dur.split(':')]
                for x in p:
                    ds = ds * 60 + x
            except ValueError:
                ds = 0
        out.append({'titulo': limpa(_txt(e, 'title'), 200),
                    'resumo': limpa(_txt(e, 'description', 'summary', 'encoded', 'content'), 600),
                    'data': _data(_txt(e, 'pubdate', 'date', 'published', 'updated')),
                    'link': link.strip(), 'audio': audio, 'dur': ds,
                    'guid': (_txt(e, 'guid', 'id') or audio or link).strip()})
    return out


def noticias(fid, n, sel=None):
    lst = feeds()
    alvo = lst if fid in ('', 'todas') else [x for x in lst if x[0] == fid]
    if fid in ('', 'todas') and sel:   # 0.2: só as fontes escolhidas no tablet (ids desconhecidos são ignorados)
        alvo = [x for x in alvo if x[0] in sel] or alvo
    if not alvo:
        return None
    todos = []
    for f in alvo:
        try:
            its = CACHE.pega('feed ' + f[0], 900, lambda u=f[2]: le_feed(baixa(u)))
        except Exception:  # noqa: BLE001
            continue
        for it in its[:40]:
            if it['titulo']:
                todos.append((it['data'], f[0], it))
    todos.sort(key=lambda x: -x[0])
    if fid in ('', 'todas'):   # misturado: no máximo 8 manchetes de cada fonte
        vistos, filtrado = {}, []
        for x in todos:
            vistos[x[1]] = vistos.get(x[1], 0) + 1
            if vistos[x[1]] <= 8:
                filtrado.append(x)
        todos = filtrado
    o = ['n\t%s\t%d\t%s\t%s' % (f, d, it['titulo'], it['resumo']) for d, f, it in todos[:n]]
    return '\n'.join(o) + ('\n' if o else '')


# ------------------------------------------------------------------ câmbio
def cambio():
    def busca():
        o, agora = [], int(time.time())
        try:
            pares = ','.join('%s-BRL' % c for c, _ in MOEDAS)
            j = baixa('https://economia.awesomeapi.com.br/json/last/' + pares, json_=True)
            for c, nome in MOEDAS:
                v = j.get(c + 'BRL')
                if v:
                    o.append('m\t%s\t%s\t%.6f\t%.2f\t%s' % (c, nome, float(v['bid']), float(v.get('pctChange') or 0),
                                                           v.get('timestamp') or agora))
        except Exception as e:  # noqa: BLE001
            log('awesomeapi:', e)
        if len(o) < len(MOEDAS) // 2:   # reserva: taxas do dia (sem variação)
            j = baixa('https://open.er-api.com/v6/latest/BRL', json_=True)
            r = j['rates']
            o = ['m\t%s\t%s\t%.6f\t0\t%d' % (c, nome, 1 / r[c], j.get('time_last_update_unix', agora))
                 for c, nome in MOEDAS if r.get(c)]
        return '\n'.join(o) + '\n'
    return CACHE.pega('cambio', 3600, busca)


# ------------------------------------------------------------------ rádios (Radio Browser)
RB = ['https://de1.api.radio-browser.info', 'https://de2.api.radio-browser.info', 'https://fi1.api.radio-browser.info']
RADIO_URL = {}


def rb(caminho):
    erro = None
    for s in RB:
        try:
            return baixa(s + caminho, json_=True)
        except Exception as e:  # noqa: BLE001
            erro = e
    raise erro


def radios(q):
    def busca():
        p = {'hidebroken': 'true', 'order': 'clickcount', 'reverse': 'true', 'limit': 60}
        if q:
            p['name'] = q
        else:
            p['countrycode'] = 'BR'
        l = rb('/json/stations/search?' + urllib.parse.urlencode(p))
        o, vistos = [], set()
        for s in l:
            nome = limpa(s.get('name'), 60)
            if not nome or nome.lower() in vistos or not s.get('url_resolved'):
                continue
            vistos.add(nome.lower())
            RADIO_URL[s['stationuuid']] = s['url_resolved']
            lugar = limpa(s.get('state') or s.get('country') or '', 40)
            fmt = ('%s %s' % (s.get('codec', ''), s.get('bitrate') or '')).strip()
            o.append('r\t%s\t%s\t%s\t%s' % (s['stationuuid'], nome, lugar, fmt))
        return '\n'.join(o[:40]) + ('\n' if o else '')
    return CACHE.pega('radios ' + q.lower(), 21600 if not q else 3600, busca)


def url_radio(rid):
    if rid in RADIO_URL:
        return RADIO_URL[rid]
    l = rb('/json/stations/byuuid/' + urllib.parse.quote(rid))
    if not l:
        return None
    RADIO_URL[rid] = l[0]['url_resolved']
    return RADIO_URL[rid]


# ------------------------------------------------------------------ podcasts
def canal_pod(url):
    b = baixa(url, prazo=40, limite=64 << 20)
    raiz = ET.fromstring(b)
    c = _filho(raiz, 'channel')
    c = c if c is not None else raiz
    return {'nome': limpa(_txt(c, 'title'), 80), 'autor': limpa(_txt(c, 'author', 'managingeditor'), 60),
            'itens': [i for i in le_feed(b) if i['audio']]}


def episodios_de(pid):
    p = next((x for x in podcasts() if x[0] == pid), None)
    if not p:
        return None, None
    return p, CACHE.pega('pod ' + pid, 3600, lambda: canal_pod(p[3]))['itens']


def epid(pid, it):
    return '%s-%s' % (pid, ident(it['guid'], 10))


def acha_ep(eid):
    pid = eid.split('-', 1)[0]
    _, its = episodios_de(pid)
    for it in its or []:
        if epid(pid, it) == eid:
            return it
    return None


def mp3_pronto(eid):
    p = os.path.join(POD, eid + '.mp3')
    return p if os.path.exists(p) else None


CONVERTENDO = set()


def converte(eid, url):
    """baixa e converte para MP3 mono 64 kbit/s CBR (posição exata pelo tamanho)"""
    with TRAVA:
        if eid in CONVERTENDO or mp3_pronto(eid):
            return
        CONVERTENDO.add(eid)
    tmp = os.path.join(POD, eid + '.parcial.mp3')
    try:
        r = subprocess.run(['ffmpeg', '-nostdin', '-loglevel', 'error', '-y', '-user_agent', UA, '-i', url, '-vn',
                            '-ac', '1', '-ar', '44100', '-b:a', '64k', '-f', 'mp3', tmp], timeout=3600)
        if r.returncode == 0 and os.path.getsize(tmp) > 10000:
            os.replace(tmp, os.path.join(POD, eid + '.mp3'))
            log('convertido', eid, os.path.getsize(os.path.join(POD, eid + '.mp3')) // 1024, 'KB')
    except Exception as e:  # noqa: BLE001
        log('converte', eid, e)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)
        with TRAVA:
            CONVERTENDO.discard(eid)


def prepara_podcasts():
    """a cada 2 h: os 2 episódios mais novos de cada podcast ficam prontos; apaga os que saíram da lista"""
    while True:
        manter = set()
        try:
            for p in podcasts():
                try:
                    _, its = episodios_de(p[0])
                except Exception as e:  # noqa: BLE001
                    log('podcast', p[1], e)
                    continue
                for it in (its or [])[:2]:
                    e = epid(p[0], it)
                    manter.add(e)
                    converte(e, it['audio'])
            # guarda também os ouvidos nos últimos 7 dias (o tablet pode voltar a eles)
            for f in os.listdir(POD):
                caminho = os.path.join(POD, f)
                if f.endswith('.mp3') and '.parcial' not in f and f[:-4] not in manter \
                        and time.time() - os.path.getatime(caminho) > 7 * 86400:
                    os.unlink(caminho)
        except Exception as e:  # noqa: BLE001
            log('prepara_podcasts', e)
        time.sleep(7200)


# ------------------------------------------------------------------ HTTP
class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'
    server_version = 'brisa-info/' + VERSAO

    def log_message(self, fmt, *a):
        log(self.address_string(), fmt % a)

    def responde(self, cod, txt, tipo='text/plain; charset=utf-8'):
        b = txt.encode() if isinstance(txt, str) else txt
        self.send_response(cod)
        self.send_header('Content-Type', tipo)
        self.send_header('Content-Length', str(len(b)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(b)

    def autorizado(self, q):
        t = self.headers.get('X-Info-Token') or (q.get('k') or [''])[0]
        return hmac.compare_digest(t.encode(), TOKEN.encode())

    def do_POST(self):
        u = urllib.parse.urlsplit(self.path)
        q = urllib.parse.parse_qs(u.query)
        if not self.autorizado(q):
            return self.responde(403, 'token\n')
        n = min(int(self.headers.get('Content-Length') or 0), 4096)
        corpo = self.rfile.read(n).decode('utf-8', 'replace').strip()
        if u.path != '/info/podcasts':
            return self.responde(404, 'rota\n')
        with TRAVA_POD:
            l = le_tsv('podcasts.tsv') or []
            if corpo.startswith('+ '):
                url = corpo[2:].strip()
                if not re.match(r'^https?://', url):
                    return self.responde(400, 'url\n')
                if any(x[3] == url for x in l if len(x) >= 4):
                    return self.responde(200, 'ok\n')
                try:
                    c = canal_pod(url)
                except Exception as e:  # noqa: BLE001
                    return self.responde(502, 'feed inválido: %s\n' % limpa(str(e), 100))
                l.append([ident(url), c['nome'], c['autor'], url])
            elif corpo.startswith('- '):
                l = [x for x in l if x[0] != corpo[2:].strip()]
            else:
                return self.responde(400, 'corpo\n')
            grava_tsv('podcasts.tsv', l, '# ID<TAB>NOME<TAB>AUTOR<TAB>URL do feed')
        return self.responde(200, 'ok\n')

    def do_GET(self):
        u = urllib.parse.urlsplit(self.path)
        q = urllib.parse.parse_qs(u.query)
        arg = lambda k, p='': (q.get(k) or [p])[0]   # noqa: E731
        if not self.autorizado(q):
            return self.responde(403, 'token\n')
        ESTAT['pedidos'] += 1
        c = u.path
        try:
            if c == '/info/estado':
                lat, lon, nome = cidade_padrao()
                return self.responde(200, 'versao=%s\ncidade=%s\npedidos=%d\nstreams=%d\n' % (
                    VERSAO, nome, ESTAT['pedidos'], ESTAT['streams']))
            if c == '/info/tempo':
                if arg('lat') and arg('lon'):
                    lat, lon, nome = float(arg('lat')), float(arg('lon')), arg('nome', '?')
                else:
                    lat, lon, nome = cidade_padrao()
                return self.responde(200, tempo(lat, lon, nome))
            if c == '/info/cidades':
                t = arg('q').strip()
                return self.responde(200, cidades(t) if len(t) >= 2 else '')
            if c == '/info/feeds':
                return self.responde(200, ''.join('f\t%s\t%s\n' % (x[0], x[1]) for x in feeds()))
            if c == '/info/noticias':
                sel = set(x for x in arg('s').split(',') if x)
                r = noticias(arg('f', 'todas'), max(1, min(int(arg('n', '40')), 120)), sel)
                return self.responde(404, 'fonte\n') if r is None else self.responde(200, r)
            if c == '/info/cambio':
                return self.responde(200, cambio())
            if c == '/info/radios':
                return self.responde(200, radios(arg('q').strip()[:60]))
            if c.startswith('/info/radio/'):
                url = url_radio(c[12:])
                if not url:
                    return self.responde(404, 'rádio\n')
                return self.audio(['-reconnect', '1', '-reconnect_streamed', '1', '-reconnect_delay_max', '5',
                                   '-i', url, '-vn', '-ac', '2', '-ar', '44100', '-b:a', '96k'], 0)
            if c == '/info/podcasts':
                return self.responde(200, ''.join('p\t%s\t%s\t%s\n' % (x[0], x[1], x[2]) for x in podcasts()))
            if c == '/info/podcasts/busca':
                t = arg('q').strip()
                if len(t) < 2:
                    return self.responde(200, '')

                def busca():
                    j = baixa('https://itunes.apple.com/search?' + urllib.parse.urlencode(
                        {'media': 'podcast', 'country': 'BR', 'limit': 15, 'term': t}), json_=True)
                    return ''.join('b\t%s\t%s\t%s\n' % (r['feedUrl'], limpa(r.get('collectionName'), 80),
                                                        limpa(r.get('artistName'), 60))
                                   for r in j.get('results', []) if r.get('feedUrl'))
                return self.responde(200, CACHE.pega('busca-pod ' + t.lower(), 86400, busca))
            if c == '/info/episodios':
                p, its = episodios_de(arg('p'))
                if p is None:
                    return self.responde(404, 'podcast\n')
                o = []
                for it in its[:30]:
                    e = epid(p[0], it)
                    pr = mp3_pronto(e)
                    dur = os.path.getsize(pr) // 8000 if pr else it['dur']
                    o.append('e\t%s\t%d\t%d\t%s\t%s\t%d' % (e, it['data'], dur, it['titulo'], limpa(it['resumo'], 300),
                                                           1 if pr else 0))
                return self.responde(200, '\n'.join(o) + ('\n' if o else ''))
            if c.startswith('/info/episodio/'):
                eid = c[15:]
                if not re.match(r'^[0-9a-f]{8}-[0-9a-f]{10}$', eid):
                    return self.responde(400, 'id\n')
                t = max(0, int(float(arg('t', '0'))))
                pr = mp3_pronto(eid)
                if pr:
                    return self.arquivo(pr, t)
                it = acha_ep(eid)
                if not it:
                    return self.responde(404, 'episódio\n')
                threading.Thread(target=converte, args=(eid, it['audio']), daemon=True).start()
                return self.audio((['-ss', str(t)] if t else []) + ['-user_agent', UA, '-i', it['audio'], '-vn',
                                  '-ac', '1', '-ar', '44100', '-b:a', '64k'], it['dur'])
            return self.responde(404, 'rota\n')
        except (BrokenPipeError, ConnectionResetError):
            return None
        except Exception as e:  # noqa: BLE001
            log('erro', c, repr(e))
            try:
                return self.responde(502, 'fonte indisponível: %s\n' % limpa(str(e), 120))
            except Exception:  # noqa: BLE001
                return None

    def arquivo(self, p, t):
        tam = os.path.getsize(p)
        ini = min(t * 8000, tam)
        self.send_response(200)
        self.send_header('Content-Type', 'audio/mpeg')
        self.send_header('Content-Length', str(tam - ini))
        self.send_header('X-Duracao', str(tam // 8000))
        self.end_headers()
        os.utime(p)
        with open(p, 'rb') as f:
            f.seek(ini)
            shutil.copyfileobj(f, self.wfile, 65536)

    def audio(self, args, dur):
        if not STREAMS.acquire(blocking=False):
            return self.responde(503, 'servidor ocupado\n')
        ESTAT['streams'] += 1
        pr = None
        try:
            pr = subprocess.Popen(['ffmpeg', '-nostdin', '-loglevel', 'error'] + args + ['-f', 'mp3', '-'],
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            primeiro = pr.stdout.read(4096)   # só responde 200 quando o áudio começou a sair
            if not primeiro:
                return self.responde(502, 'a fonte de áudio não respondeu\n')
            self.send_response(200)
            self.send_header('Content-Type', 'audio/mpeg')
            if dur:
                self.send_header('X-Duracao', str(dur))
            self.end_headers()
            self.wfile.write(primeiro)
            while True:
                b = pr.stdout.read(16384)
                if not b:
                    break
                self.wfile.write(b)
        except (BrokenPipeError, ConnectionResetError):
            pass
        finally:
            if pr:
                pr.kill()
                pr.wait()
            STREAMS.release()


def main():
    feeds()
    threading.Thread(target=prepara_podcasts, daemon=True).start()
    h, p = ESCUTA.rsplit(':', 1)
    s = ThreadingHTTPServer((h, int(p)), H)
    s.daemon_threads = True
    log('brisa-info', VERSAO, 'em', ESCUTA)
    s.serve_forever()


if __name__ == '__main__':
    main()
