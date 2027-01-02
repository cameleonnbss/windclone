            moves = 0
            all_deadline = time.time() + 75.0
            while moves < 40 and time.time() < all_deadline:
                ps = _pos_rx.findall(log_text()[mark:])
                if not ps:
                    time.sleep(0.2)
                    continue
                x, y, a, f0 = map(int, ps[-1])
                delta = ((target - a + 180) % 360) - 180
                if abs(delta) <= 1:
                    # Let a split relative move land before accepting.
                    time.sleep(0.35)
                    ps2 = _pos_rx.findall(log_text()[mark:])
                    if ps2:
                        a3 = int(ps2[-1][2])
                        if abs(((target - a3 + 180) % 360) - 180) <= 1:
                            return int(ps2[-1][0]), int(ps2[-1][1]), a3
                    continue
                dx = int(round(delta / gain))
                if dx > 20:
                    dx = 20
                if dx < -20:
                    dx = -20
                if dx == 0:
                    dx = 1 if delta > 0 else -1
                mon.move_rel(dx, 0)
                q = None
                deadline = time.time() + 5.0
                while time.time() < deadline:
                    time.sleep(0.1)
                    qs = _pos_rx.findall(log_text()[mark:])
                    if not qs:
                        continue
                    qx, qy, qa, qf = map(int, qs[-1])
                    if qf > f0:
                        q = (qx, qy, qa, qf)
                        break
                if q is None:
                    continue
                moves += 1
                got = ((q[2] - a + 180) % 360) - 180
                if got != 0 and (got > 0) == (dx > 0) and abs(got) < 90:
                    g = abs(got) / abs(dx)
                    if 0.05 < g < 5.0:
                        gain = 0.35 * gain + 65.0 / 100.0 * g
