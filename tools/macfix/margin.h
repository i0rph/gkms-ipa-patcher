// 그림에 처음부터 그려져 있는 흐린 여백 찾기

/// 이벤트 그림 가운데에는 본래 그림의 양옆에 흐린 여백을 붙여 만든 것이 있다. 넓은 화면에서는 그 여백이 시작되는 곳에 세로 줄이 보인다.
/// 여백은 끝에서부터 잔무늬가 거의 없다가, 본래 그림이 시작되는 한 줄에서만 색이 확 바뀐다. 양쪽에 모두 그런 줄이 있을 때만 여백으로 본다.
/// pixels는 한 점이 4바이트다. margin에는 왼쪽과 오른쪽 여백의 너비를 그림 너비에 대한 비율로 넣는다.
static bool findMargins(const uint8_t *pixels, int width, int height, float margin[2]) {
    const int first = width * 25 / 1000, last = width * 13 / 100; // 여백으로 볼 너비는 2.5~13%. 이보다 좁으면 끝에 민무늬 벽이 있는 그림과 구분되지 않는다
    const int jump = 10, few = height / 16, near = 8; // 줄 바로 앞의 몇 점에는 그림을 압축할 때 생긴 잡티가 있다
    int edge[2] = {0, 0};
    for (int side = 0; side < 2; side++) {
        int noisy = 0; // 잔무늬가 처음 보인 점
        for (int x = 3; x <= last && !edge[side]; x++) {
            int loud = 0, rough = 0; // 옆과 색이 확 다른 줄 수, 위아래로 잔무늬가 있는 줄 수
            for (int y = 1; y < height - 1; y++) {
                const uint8_t *at = pixels + ((size_t)y * width + (side ? width - 1 - x : x)) * 4, *back = side ? at + 12 : at - 12;
                int across = 0, down = 0;
                for (int c = 0; c < 4; c++) {
                    across = MAX(across, abs(at[c] - back[c]));
                    down = MAX(down, abs(at[c - width * 4] - 2 * at[c] + at[c + width * 4]));
                }
                loud += across >= jump;
                rough += down >= jump;
            }
            if (loud * 3 >= height) edge[side] = x;
            else if ((loud > few || rough > few) && !noisy) noisy = x;
        }
        if (edge[side] < first || (noisy && noisy < edge[side] - near)) return false;
    }
    if (edge[0] > edge[1] * 5 / 2 || edge[1] > edge[0] * 5 / 2) return false;
    for (int side = 0; side < 2; side++) margin[side] = (float)(edge[side] + 3) / width; // 줄이 두세 점에 걸쳐 있어 조금 더 안쪽부터 본래 그림으로 본다
    return true;
}
