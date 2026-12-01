#pragma once

static const char webpage[] = R"HTML(
<!doctype html>
<html lang="pl">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Logger PUTM</title>

    <style>
        :root {
            color-scheme: dark;
            --background: #10141c;
            --surface: #1b2330;
            --surface-raised: #202b3a;
            --border: #344154;
            --text: #e2e8f0;
            --muted: #94a3b8;
            --accent: #42638b;
            --accent-hover: #50769f;
            --danger: #ef4444;
            --success: #22c55e;
        }

        * {
            box-sizing: border-box;
        }

        body {
            max-width: 960px;
            margin: 0 auto;
            padding: 20px;
            background: var(--background);
            color: var(--text);
            font: 15px system-ui, sans-serif;
        }

        h1 {
            margin-bottom: 4px;
        }

        h2 {
            margin-top: 20px;
        }

        small,
        .muted {
            color: var(--muted);
        }

        .panel {
            margin: 16px 0;
            padding: 16px;
            border: 1px solid var(--border);
            border-radius: 12px;
            background: var(--surface);
        }

        .row {
            display: flex;
            flex-wrap: wrap;
            align-items: center;
            gap: 10px;
        }

        .status-row {
            display: flex;
            align-items: center;
            justify-content: space-between;
            gap: 12px;
        }

        .device-status {
            display: inline-flex;
            align-items: center;
            gap: 8px;
            flex-shrink: 0;
            padding: 8px 10px;
            border: 1px solid var(--border);
            border-radius: 7px;
            background: var(--background);
            font-weight: 700;
        }

        .device-status::before {
            width: 10px;
            height: 10px;
            border-radius: 50%;
            background: var(--danger);
            box-shadow: 0 0 8px color-mix(in srgb, var(--danger) 65%, transparent);
            content: '';
        }

        .device-status.online {
            color: #4ade80;
        }

        .device-status.online::before {
            background: var(--success);
            box-shadow: 0 0 8px color-mix(in srgb, var(--success) 65%, transparent);
        }

        .device-status.offline {
            color: #f87171;
        }

        .stats {
            display: grid;
            grid-template-columns: repeat(3, 1fr);
            gap: 10px;
        }

        .stat {
            padding: 12px;
            border-radius: 8px;
            background: var(--background);
        }

        .stat strong {
            display: block;
            margin-top: 5px;
            font-size: 25px;
        }

        button,
        select {
            padding: 9px;
            border: 1px solid #45566e;
            border-radius: 7px;
            background: #25344a;
            color: var(--text);
            font: inherit;
            cursor: pointer;
        }

        button:hover:not(:disabled),
        button:focus-visible,
        select:focus-visible {
            border-color: #6a86aa;
            outline: none;
        }

        button:disabled {
            opacity: 0.45;
            cursor: default;
        }

        button.active {
            background: var(--accent);
        }

        .danger-button {
            border-color: #9f3a3a;
            background: #7f1d1d;
            color: #fee2e2;
        }

        .danger-button:hover:not(:disabled),
        .danger-button:focus-visible {
            border-color: #ef4444;
            background: #991b1b;
        }

        .error {
            margin: 10px 0;
            padding: 12px;
            border-left: 4px solid var(--danger);
            border-radius: 7px;
            background: var(--background);
        }

        .error.fixed {
            border-color: var(--success);
        }

        .code {
            margin: 8px 0;
            overflow-wrap: anywhere;
            font: 600 16px monospace;
        }

        .green {
            color: #4ade80;
        }

        .red {
            color: #f87171;
        }

        #notice {
            white-space: pre-wrap;
        }

        #notice.warning {
            padding: 10px;
            border-left: 4px solid #f59e0b;
            border-radius: 6px;
            background: var(--background);
            color: #fbbf24;
        }

        #notice.danger {
            padding: 10px;
            border-left: 4px solid var(--danger);
            border-radius: 6px;
            background: var(--background);
            color: #f87171;
        }

        progress {
            width: 100%;
            height: 12px;
        }

        footer {
            margin: 25px 0;
            color: var(--muted);
            text-align: center;
        }

        @media (max-width: 500px) {
            body {
                padding: 12px;
            }

            .stat {
                padding: 8px;
            }

            .stat strong {
                font-size: 21px;
            }
        }
    </style>
</head>

<body>
    <h1>Logger PUTM</h1>
    

    <div class="panel">
        <div class="status-row">
            <strong id="status">Łączenie...</strong>
            <div id="stm32-status" class="device-status offline" role="status">
                STM32 OFFLINE
            </div>
        </div>
        <p id="clock"></p>
        <small id="ntp"></small>
        <p id="memory"></p>
        <progress id="usage" max="100" value="0"></progress>
        <p id="notice" class="red" role="status"></p>
    </div>

    <main class="panel">
        <div class="row">
            <button id="today" class="active">Dzisiejsze błędy</button>
            <button id="archive">Archiwum dni</button>
            <button id="export" type="button">Eksportuj CSV</button>
            <select id="days" hidden aria-label="Dzień archiwum"></select>
        </div>

        <h2 id="heading">Błędy</h2>

        <div class="stats">
            <div class="stat">
                Wszystkie
                <strong id="total">0</strong>
            </div>
            <div class="stat">
                Aktywne
                <strong id="active" class="red">0</strong>
            </div>
            <div class="stat">
                Naprawione
                <strong id="fixed" class="green">0</strong>
            </div>
        </div>

        <p>
            <label>
                Filtr:
                <select id="filter">
                    <option value="all">Wszystkie</option>
                    <option value="active">Aktywne</option>
                    <option value="fixed">Naprawione</option>
                </select>
            </label>
        </p>

        <div id="logs"></div>

        <div class="row">
            <button id="prev">Nowsze</button>
            <span id="page"></span>
            <button id="next">Starsze</button>
        </div>
    </main>

    <footer>
        <p>STM32 NUCLEO-C092RC · ESP32-S3</p>
        <button id="clear-logs" type="button" class="danger-button">AWARYJNIE WYCZYŚĆ WSZYSTKIE LOGI</button>
    </footer>

    <script>
        const $ = id => document.getElementById(id);

        let mode = 'today';
        let day = '';
        let page = 0;
        let busy = false;
        let again = false;
        let revision = 0;

        async function api(url, options) {
            const response = await fetch(url, {
                cache: 'no-store',
                ...options
            });
            const data = await response.json();

            if (!response.ok) {
                throw Error(data.error || 'Błąd HTTP');
            }

            return data;
        }

        function refresh() {
            revision++;

            if (busy) {
                again = true;
                return;
            }

            update();
        }

        function choose(modeNew) {
            mode = modeNew;
            page = 0;
            $('days').hidden = mode === 'today';
            $('today').classList.toggle('active', mode === 'today');
            $('archive').classList.toggle('active', mode === 'archive');
            refresh();
        }

        $('today').onclick = () => choose('today');
        $('archive').onclick = () => choose('archive');
        $('export').onclick = () => {
            window.location.assign('/export');
        };

        $('days').onchange = () => {
            day = $('days').value;
            page = 0;
            refresh();
        };

        $('filter').onchange = () => {
            page = 0;
            refresh();
        };

        $('prev').onclick = () => {
            if (page > 0) {
                page--;
                refresh();
            }
        };

        $('next').onclick = () => {
            page++;
            refresh();
        };

        function showRows(data, selected) {
            $('total').textContent = data.total;
            $('fixed').textContent = data.fixed;
            $('active').textContent = data.total - data.fixed;
            $('logs').replaceChildren();

            for (const record of data.rows) {
                const card = document.createElement('article');
                card.className = 'error' + (record.fixed ? ' fixed' : '');

                const timestamp = document.createElement('small');
                timestamp.textContent = record.time + ' · ' +
                    (record.fixed ? 'NAPRAWIONY' : 'AKTYWNY');

                const code = document.createElement('div');
                code.className = 'code';
                code.textContent = record.message;

                const button = document.createElement('button');
                button.textContent = record.fixed
                    ? 'Przywróć błąd'
                    : 'Oznacz jako naprawiony';

                button.onclick = async () => {
                    button.disabled = true;

                    try {
                        await api('/fix?' + new URLSearchParams({
                            day: selected,
                            id: String(record.id),
                            fixed: record.fixed ? '0' : '1'
                        }), { method: 'POST' });

                        refresh();
                    } catch (error) {
                        $('notice').textContent = error.message;
                        button.disabled = false;
                    }
                };

                card.append(timestamp, code, button);
                $('logs').append(card);
            }

            if (!data.rows.length) {
                $('logs').textContent = 'Brak błędów w tym widoku.';
            }

            const pages = Math.max(1, Math.ceil(data.matched / 50));
            $('page').textContent = `Strona ${page + 1} / ${pages}`;
            $('prev').disabled = page === 0;
            $('next').disabled = page + 1 >= pages;

            if (data.damaged) {
                $('notice').textContent += '\nUwaga: niepełny lub uszkodzony plik dnia.';
            }
        }

        async function update() {
            if (busy) {
                return;
            }

            busy = true;
            const rev = revision;

            try {
                const info = await api('/days');

                if (rev !== revision) {
                    return;
                }

                $('status').textContent = 'ESP32 ONLINE';
                $('status').className = 'green';

                const stm32Status = $('stm32-status');
                stm32Status.textContent = info.stm32 ? 'STM32 ONLINE' : 'STM32 OFFLINE';
                stm32Status.classList.toggle('online', info.stm32 === true);
                stm32Status.classList.toggle('offline', info.stm32 !== true);

                $('clock').textContent = info.time;
                $('ntp').textContent = info.ntp
                    ? 'Czas dostępny (NTP)'
                    : 'Brak synchronizacji czasu';

                const usagePercent = info.capacity
                    ? 100 * info.used / info.capacity
                    : 0;

                $('memory').textContent = info.storage
                    ? `LittleFS: ${(info.used / 1000000).toFixed(2)} / ${(info.capacity / 1000000).toFixed(2)} MB (${usagePercent.toFixed(1)}%)`
                    : 'LittleFS niedostępny';

                $('usage').value = usagePercent;

                const notices = [];
                let noticeClass = '';
                if (!info.storage) {
                    notices.push('Archiwum niedostępne. Sprawdź terminal.');
                    noticeClass = 'danger';
                } else if (info.noSpace) {
                    notices.push('Brak pamięci: nie można bezpiecznie odzyskać miejsca bez usuwania nierozwiązanych błędów.');
                    notices.push('Liczba niezapisanych błędów: ' + info.lost);
                    noticeClass = 'danger';
                } else if (usagePercent > 95) {
                    notices.push('Wykorzystanie przekroczyło 95%. Usuwane są najstarsze naprawione rekordy.');
                    noticeClass = 'warning';
                } else if (usagePercent > 80) {
                    notices.push('Ostrzeżenie: wykorzystanie LittleFS przekroczyło 80%.');
                    noticeClass = 'warning';
                }

                if (info.lost && !info.noSpace) {
                    notices.push('Niezapisane lub odrzucone ramki od uruchomienia: ' + info.lost + '.');
                }
                $('notice').textContent = notices.join('\n');
                $('notice').className = noticeClass;

                const days = info.days.sort((a, b) => {
                    if (a.day === 'unsynced') {
                        return 1;
                    }

                    if (b.day === 'unsynced') {
                        return -1;
                    }

                    return b.day.localeCompare(a.day);
                });


                if (!day || !days.some(item => item.day === day)) {
                    day = days[0]?.day || info.today;
                }

                $('days').replaceChildren();

                for (const item of days) {
                    const option = document.createElement('option');
                    option.value = item.day;
                    option.textContent =
                        (item.day === 'unsynced'
                            ? 'Bez daty (przed NTP)'
                            : item.day) + ' — ' + item.count;
                    $('days').append(option);
                }

                $('days').value = day;

                const selected = mode === 'today' ? info.today : day;
                $('heading').textContent = selected === 'unsynced'
                    ? 'Błędy bez daty'
                    : selected;

                if (!info.storage) {
                    return;
                }

                const data = await api('/records?' + new URLSearchParams({
                    day: selected,
                    filter: $('filter').value,
                    page: String(page)
                }));

                if (rev !== revision) {
                    return;
                }

                if (page > 0 && page >=
                    Math.max(1, Math.ceil(data.matched / 50))) {
                    page = 0;
                    again = true;
                    return;
                }

                showRows(data, selected);
            } catch (error) {
                $('status').textContent = 'Błąd połączenia lub archiwum';
                $('status').className = 'red';
                $('notice').textContent = error.message;
            } finally {
                busy = false;

                if (again) {
                    again = false;
                    update();
                }
            }
        }

        $('clear-logs').onclick = async () => {
            if (!window.confirm('Usunąć wszystkie zapisane logi STM32 z ESP32?')) {
                return;
            }

            if (!window.confirm('To działanie jest nieodwracalne. Potwierdzasz AWARYJNE czyszczenie?')) {
                return;
            }

            const button = $('clear-logs');
            button.disabled = true;

            try {
                await api('/clear', { method: 'POST' });
                $('notice').textContent = 'Wszystkie logi STM32 zostały usunięte.';
                page = 0;
                refresh();
            } catch (error) {
                $('notice').textContent = error.message;
            } finally {
                button.disabled = false;
            }
        };

        update();
        setInterval(update, 3000);
    </script>
</body>
</html>
)HTML";
