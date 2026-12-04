#!/bin/sh
# Запускать через make test при остановленном сервере.
set -eu
bin=$(pwd)
tmp=$(mktemp -d)
cd "$tmp"
server=
alice=
bob=
first=
second=

cleanup() {
    for pid in $alice $bob $first $second $server; do
        kill "$pid" 2>/dev/null || true
    done
    cd "$bin"
    rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

# Ожидаем конкретную строку, а не произвольную паузу после отправки.
expect() {
    i=0
    until grep -Fq "$2" "$1"; do
        i=$((i + 1))
        if [ "$i" -ge 100 ]; then
            echo "Не дождались строки «$2» в $1"
            cat "$1"
            exit 1
        fi
        sleep 0.05
    done
}

start_server() {
    "$bin/server" >server.log 2>&1 &
    server=$!
    expect server.log "Сервер запущен"
}

start_server
mkfifo a.in b.in
exec 3<>a.in 4<>b.in
"$bin/client" alice <a.in >a.log 2>&1 &
alice=$!
"$bin/client" bob <b.in >b.log 2>&1 &
bob=$!
expect a.log "OK Вход выполнен: alice"
expect b.log "OK Вход выполнен: bob"
echo "01  Два клиента вошли"

if "$bin/client" alice </dev/null >duplicate.log 2>&1; then exit 1; fi
expect duplicate.log "логин занят"
echo "02  Повторный вход отклонён"

echo "/msg bob План на среду" >&3
expect b.log "alice -> bob: План на среду"
echo "/msg alice Встреча в 15:00" >&4
expect a.log "bob -> alice: Встреча в 15:00"
echo "03  Сообщения получены в обе стороны без запроса истории"

echo "/history bob" >&3
expect a.log "Найдено: 2"
echo "04  В диалоге есть оба направления"

echo "/search alice на среду" >&4
expect b.log "Найдено: 1"
echo "05  Поиск русской фразы с пробелом"

printf '/search * План\n/history alice\n/quit\n' | "$bin/client" eva >eva.log
test "$(grep -c 'Найдено: 0' eva.log)" -eq 2
if grep -q 'alice -> bob' eva.log; then exit 1; fi
echo "06  Третий логин не видит чужую переписку"

echo "/msg bob" >&3
expect a.log "Неверная команда"
test "$(wc -l < history.tsv)" -eq 2
echo "07  Пустое сообщение не записано"

echo "/quit" >&4
wait "$bob"
bob=
echo "/msg bob Данные для отчёта" >&3
expect a.log "bob сейчас недоступен"
echo "08  Сообщение сохранено для отключённого адресата"

echo "/quit" >&3
wait "$alice"
alice=
kill "$server"
wait "$server"
server=
start_server
printf 'bob\n/history alice\n/search * для отчёта\n/quit\n' | "$bin/client" >after.log
expect after.log "Найдено: 3"
expect after.log "Найдено: 1"
expect after.log "alice -> bob: Данные для отчёта"
echo "09  После перезапуска история и поиск работают"

"$bin/client" alice <a.in >again.log 2>&1 &
alice=$!
expect again.log "OK Вход выполнен: alice"
kill -KILL "$alice"
wait "$alice" 2>/dev/null || true
alice=
printf '/quit\n' | "$bin/client" alice >relogin.log
expect relogin.log "OK Вход выполнен: alice"
echo "10  После аварийного выхода логин снова свободен"

# Два одновременных отправителя. У каждого сообщения свой номер.
echo "11  Проверка параллельной отправки"
for n in 10 100 1000; do
    "$bin/client" reader <b.in >reader.log 2>&1 &
    bob=$!
    expect reader.log "OK Вход выполнен: reader"
    awk -v n="$n" 'BEGIN {for (i=1; i<=n; i++) print "/msg reader test-" n "-" i}' >commands
    "$bin/client" left <commands >left.log &
    first=$!
    "$bin/client" right <commands >right.log &
    second=$!
    wait "$first"
    first=
    wait "$second"
    second=
    echo "/quit" >&4
    wait "$bob"
    bob=
    total=$(grep -c ' -> reader: test-' reader.log)
    test "$total" -eq "$((2*n))"
    for sender in left right; do
        sed "s|^/msg reader |$sender -> reader: |" commands | sort >expected
        grep "$sender -> reader: " reader.log | cut -d ' ' -f 3- | sort >received
        cmp expected received
    done
    printf '/search * test-%s-\n/quit\n' "$n" | "$bin/client" reader >search.log
    grep -Fxq "Найдено: $total" search.log
    test "$(grep -c ' -> reader: test-' search.log)" -eq "$total"
    echo "    Отправлено $((2*n)), получено $total, найдено $total"
done
echo "Все проверки пройдены."
