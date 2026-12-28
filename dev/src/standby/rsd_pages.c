#include "rsd_pages.h"
#include "s1e_conf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int kind_from_str(const char *s)
{
    if (strcmp(s, "dashboard") == 0)  return PG_DASHBOARD;
    if (strcmp(s, "energy") == 0)     return PG_ENERGY;
    if (strcmp(s, "lights") == 0)     return PG_LIGHTS;
    if (strcmp(s, "covers") == 0)     return PG_COVERS;
    if (strcmp(s, "climate") == 0)    return PG_CLIMATE;
    if (strcmp(s, "floor_heat") == 0) return PG_FLOOR_HEAT;
    if (strcmp(s, "humidifier") == 0) return PG_HUMIDIFIER;
    if (strcmp(s, "purifier") == 0)   return PG_PURIFIER;
    if (strcmp(s, "vacuum") == 0)     return PG_VACUUM;
    if (strcmp(s, "scenes") == 0)     return PG_SCENES;
    if (strcmp(s, "media") == 0)      return PG_MEDIA;
    if (strcmp(s, "camera") == 0)     return PG_CAMERA;
    return -1;
}

const char *rsd_page_kind_name(int kind)
{
    switch (kind) {
    case PG_DASHBOARD:  return "综合首页";
    case PG_ENERGY:     return "全屋用电";
    case PG_LIGHTS:     return "灯控";
    case PG_COVERS:     return "窗帘";
    case PG_CLIMATE:    return "空调";
    case PG_FLOOR_HEAT: return "地暖";
    case PG_HUMIDIFIER: return "除湿";
    case PG_PURIFIER:   return "净化新风";
    case PG_VACUUM:     return "扫地机";
    case PG_SCENES:     return "场景";
    case PG_MEDIA:      return "媒体";
    case PG_CAMERA:     return "监控摄像头";
    default:            return "页面";
    }
}

void rsd_pages_init_defaults(rsd_pages_cfg *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->rule_count = RSD_PAGE_MAX;
    for (int i = 0; i < RSD_PAGE_MAX; i++) {
        cfg->rules[i].kind = i;
        cfg->rules[i].mode = (i == PG_DASHBOARD) ? PMODE_SHOW : PMODE_AUTO;
        cfg->rules[i].ent_count = 0;
    }
}

static const char *find_matching_delim(const char *p, char open_ch, char close_ch)
{
    int depth = 0, in_str = 0;
    for (; *p; p++) {
        if (*p == '"' && (p == 0 || p[-1] != '\\')) in_str = !in_str;
        if (in_str) continue;
        if (*p == open_ch) depth++;
        else if (*p == close_ch) {
            depth--;
            if (depth == 0) return p;
        }
    }
    return NULL;
}

static void parse_pages_json(rsd_pages_cfg *cfg, const char *json)
{
    const char *p = strstr(json, "\"pages\"");
    if (!p) return;
    p = strchr(p, '[');
    if (!p) return;
    const char *arr_end = find_matching_delim(p, '[', ']');
    if (!arr_end) return;

    rsd_pages_cfg tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.mtime = cfg->mtime;

    p++;
    while (p < arr_end && tmp.rule_count < RSD_PAGE_MAX) {
        while (p < arr_end && *p != '{') p++;
        if (p >= arr_end) break;
        const char *obj_end = find_matching_delim(p, '{', '}');
        if (!obj_end || obj_end > arr_end) break;

        size_t olen = (size_t)(obj_end - p + 1);
        char *obuf = (char *)malloc(olen + 1);
        if (!obuf) break;
        memcpy(obuf, p, olen);
        obuf[olen] = '\0';

        char id[32] = "", mode[16] = "auto";
        s1e_json_get_string(obuf, "id", id, sizeof(id));
        s1e_json_get_string(obuf, "mode", mode, sizeof(mode));
        int k = kind_from_str(id);
        if (k >= 0) {
            rsd_page_rule *r = &tmp.rules[tmp.rule_count++];
            r->kind = k;
            if (strcmp(mode, "show") == 0) r->mode = PMODE_SHOW;
            else if (strcmp(mode, "hide") == 0) r->mode = PMODE_HIDE;
            else r->mode = PMODE_AUTO;
            r->ent_count = 0;

            const char *ep = strstr(obuf, "\"entities\"");
            if (ep && (ep = strchr(ep, '['))) {
                const char *eend = find_matching_delim(ep, '[', ']');
                if (eend) {
                    ep++;
                    while (ep < eend && r->ent_count < RSD_PAGE_MAX_ENTS) {
                        while (ep < eend && *ep != '{') ep++;
                        if (ep >= eend) break;
                        const char *eo = find_matching_delim(ep, '{', '}');
                        if (!eo || eo > eend) break;
                        size_t el = (size_t)(eo - ep + 1);
                        char eb[256];
                        if (el >= sizeof(eb)) el = sizeof(eb) - 1;
                        memcpy(eb, ep, el);
                        eb[el] = '\0';

                        rsd_ent_ref *er = &r->ents[r->ent_count];
                        er->entity_id[0] = '\0';
                        er->name[0] = '\0';
                        s1e_json_get_string(eb, "entity_id", er->entity_id, sizeof(er->entity_id));
                        s1e_json_get_string(eb, "name", er->name, sizeof(er->name));
                        rsd_unescape_json_utf8(er->name);
                        if (er->entity_id[0]) r->ent_count++;
                        ep = eo + 1;
                    }
                }
            }
        }
        free(obuf);
        p = obj_end + 1;
    }

    if (tmp.rule_count > 0) {
        *cfg = tmp;
    }
}

int rsd_pages_reload_if_changed(rsd_pages_cfg *cfg, const char *path_override)
{
    const char *p = (path_override && *path_override) ? path_override : RSD_PAGES_CFG;
    struct stat sb;
    if (stat(p, &sb) != 0) {
        if (cfg->rule_count == 0) rsd_pages_init_defaults(cfg);
        return 0;
    }
    if (sb.st_mtime == cfg->mtime && cfg->rule_count > 0) return 0;

    FILE *f = fopen(p, "r");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 65536) { fclose(f); return 0; }

    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return 0; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';

    cfg->mtime = sb.st_mtime;
    parse_pages_json(cfg, buf);
    free(buf);
    fprintf(stderr, "[pages] 已加载 %s（共 %d 个模板配置）\n", p, cfg->rule_count);
    return 1;
}

static const char *find_state_obj(const char *states_json, const char *eid,
                                  char *out_buf, size_t cap)
{
    if (!states_json || !eid || !*eid) return NULL;
    char pat[80];
    snprintf(pat, sizeof(pat), "\"%s\"", eid);
    const char *p = strstr(states_json, pat);
    if (!p) return NULL;
    const char *next = strstr(p + strlen(pat), "\"entity_id\"");
    size_t n = next ? (size_t)(next - p) : strlen(p);
    if (n >= cap) n = cap - 1;
    memcpy(out_buf, p, n);
    out_buf[n] = '\0';
    return out_buf;
}

void rsd_pages_apply_to_state(const rsd_pages_cfg *cfg, rsd_state *st, const char *states_json)
{
    if (!cfg || !st || !states_json || !*states_json) return;
    static char eb[2048];

    for (int i = 0; i < cfg->rule_count; i++) {
        const rsd_page_rule *r = &cfg->rules[i];
        if (r->ent_count <= 0) continue;

        if (r->kind == PG_LIGHTS) {
            st->light_count = 0;
            for (int j = 0; j < r->ent_count && st->light_count < RSD_MAX_LIGHTS; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_ha_tile *tl = &st->lights[st->light_count++];
                memset(tl, 0, sizeof(*tl));
                snprintf(tl->entity_id, sizeof(tl->entity_id), "%s", er->entity_id);
                const char *dot = strchr(er->entity_id, '.');
                size_t dl = dot ? (size_t)(dot - er->entity_id) : 5;
                if (dl >= sizeof(tl->domain)) dl = sizeof(tl->domain) - 1;
                memcpy(tl->domain, er->entity_id, dl);
                tl->domain[dl] = '\0';
                if (strncmp(er->entity_id, "relay.", 6) == 0) {
                    tl->relay_idx = atoi(er->entity_id + 6);
                    int ri = tl->relay_idx - 1;
                    tl->is_on = (ri >= 0 && ri < 3 && st->relays[ri] == 1) ? 1 : 0;
                    snprintf(tl->label, sizeof(tl->label), "%s", er->name[0] ? er->name : "物理开关");
                } else {
                    char sv[24] = "";
                    if (find_state_obj(states_json, er->entity_id, eb, sizeof(eb))) {
                        s1e_json_get_string(eb, "state", sv, sizeof(sv));
                        tl->is_on = (strcmp(sv, "on") == 0) ? 1 : 0;
                    }
                    snprintf(tl->label, sizeof(tl->label), "%s", er->name[0] ? er->name : er->entity_id);
                }
            }
        } else if (r->kind == PG_COVERS) {
            st->cover_count = 0;
            for (int j = 0; j < r->ent_count && st->cover_count < RSD_MAX_COVERS; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_cover *cv = &st->covers[st->cover_count++];
                memset(cv, 0, sizeof(*cv));
                snprintf(cv->entity_id, sizeof(cv->entity_id), "%s", er->entity_id);
                snprintf(cv->label, sizeof(cv->label), "%s", er->name[0] ? er->name : "窗帘");
                if (find_state_obj(states_json, er->entity_id, eb, sizeof(eb))) {
                    s1e_json_get_string(eb, "state", cv->state, sizeof(cv->state));
                    int pos = s1e_json_get_int(eb, "current_position", -1);
                    if (pos < 0) pos = (strcmp(cv->state, "open") == 0) ? 100 : 0;
                    cv->position = pos;
                }
            }
            if (st->cover_idx >= st->cover_count) st->cover_idx = 0;
        } else if (r->kind == PG_CLIMATE || r->kind == PG_FLOOR_HEAT) {
            rsd_climate *arr = (r->kind == PG_CLIMATE) ? st->climates : st->floor_heats;
            int *cnt = (r->kind == PG_CLIMATE) ? &st->climate_count : &st->floor_heat_count;
            int *idx = (r->kind == PG_CLIMATE) ? &st->climate_idx : &st->floor_heat_idx;
            *cnt = 0;
            for (int j = 0; j < r->ent_count && *cnt < RSD_MAX_CLIMATES; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_climate *cl = &arr[(*cnt)++];
                memset(cl, 0, sizeof(*cl));
                snprintf(cl->entity_id, sizeof(cl->entity_id), "%s", er->entity_id);
                snprintf(cl->label, sizeof(cl->label), "%s",
                         er->name[0] ? er->name : (r->kind == PG_CLIMATE ? "空调" : "地暖"));
                cl->target_temp = 24;
                cl->current_temp = 24;
                snprintf(cl->hvac_mode, sizeof(cl->hvac_mode), "off");
                if (find_state_obj(states_json, er->entity_id, eb, sizeof(eb))) {
                    s1e_json_get_string(eb, "state", cl->hvac_mode, sizeof(cl->hvac_mode));
                    int tt = s1e_json_get_int(eb, "temperature", 24);
                    int ct = s1e_json_get_int(eb, "current_temperature", tt);
                    cl->target_temp = (tt >= 10 && tt <= 35) ? tt : 24;
                    cl->current_temp = (ct > -50 && ct < 80) ? ct : cl->target_temp;
                }
                cl->valid = 1;
            }
            if (*idx >= *cnt) *idx = 0;
            if (r->kind == PG_CLIMATE && *cnt > 0) st->climate = st->climates[*idx];
        } else if (r->kind == PG_PURIFIER) {
            st->fan_count = 0;
            for (int j = 0; j < r->ent_count && st->fan_count < RSD_MAX_FANS; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_fan *fn = &st->fans[st->fan_count++];
                memset(fn, 0, sizeof(*fn));
                snprintf(fn->entity_id, sizeof(fn->entity_id), "%s", er->entity_id);
                snprintf(fn->label, sizeof(fn->label), "%s", er->name[0] ? er->name : "净化器");
                fn->is_purifier = 1;
                if (find_state_obj(states_json, er->entity_id, eb, sizeof(eb))) {
                    char sv[24] = "";
                    s1e_json_get_string(eb, "state", sv, sizeof(sv));
                    fn->is_on = (strcmp(sv, "on") == 0) ? 1 : 0;
                    fn->percentage = s1e_json_get_int(eb, "percentage", fn->is_on ? 50 : 0);
                    fn->oscillating = (strstr(eb, "\"oscillating\":true") ||
                                       strstr(eb, "\"oscillating\": true")) ? 1 : 0;
                }
            }
            if (st->fan_idx >= st->fan_count) st->fan_idx = 0;
        } else if (r->kind == PG_HUMIDIFIER) {
            st->hum_count = 0;
            for (int j = 0; j < r->ent_count && st->hum_count < RSD_MAX_HUMS; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_humidifier *hm = &st->hums[st->hum_count++];
                memset(hm, 0, sizeof(*hm));
                snprintf(hm->entity_id, sizeof(hm->entity_id), "%s", er->entity_id);
                snprintf(hm->label, sizeof(hm->label), "%s", er->name[0] ? er->name : "除湿机");
                hm->target_hum = 50;
                hm->current_hum = -1;
                if (find_state_obj(states_json, er->entity_id, eb, sizeof(eb))) {
                    char sv[24] = "";
                    s1e_json_get_string(eb, "state", sv, sizeof(sv));
                    hm->is_on = (strcmp(sv, "on") == 0) ? 1 : 0;
                    hm->target_hum = s1e_json_get_int(eb, "humidity", 50);
                    hm->current_hum = s1e_json_get_int(eb, "current_humidity", -1);
                }
                hm->valid = 1;
            }
            if (st->hum_idx >= st->hum_count) st->hum_idx = 0;
            if (st->hum_count > 0) st->hum = st->hums[st->hum_idx];
        } else if (r->kind == PG_VACUUM) {
            st->vacuum_count = 0;
            for (int j = 0; j < r->ent_count && st->vacuum_count < RSD_MAX_VACUUMS; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_vacuum *vc = &st->vacuums[st->vacuum_count++];
                memset(vc, 0, sizeof(*vc));
                snprintf(vc->entity_id, sizeof(vc->entity_id), "%s", er->entity_id);
                snprintf(vc->label, sizeof(vc->label), "%s", er->name[0] ? er->name : "扫地机");
                vc->battery = -1;
                if (find_state_obj(states_json, er->entity_id, eb, sizeof(eb))) {
                    s1e_json_get_string(eb, "state", vc->state, sizeof(vc->state));
                    vc->battery = s1e_json_get_int(eb, "battery_level", -1);
                    if (vc->battery < 0) vc->battery = s1e_json_get_int(eb, "battery", -1);
                }
            }
            if (st->vacuum_idx >= st->vacuum_count) st->vacuum_idx = 0;
        } else if (r->kind == PG_CAMERA) {
            st->camera_count = 0;
            for (int j = 0; j < r->ent_count && st->camera_count < RSD_MAX_CAMERAS; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_camera *cm = &st->cameras[st->camera_count++];
                memset(cm, 0, sizeof(*cm));
                snprintf(cm->entity_id, sizeof(cm->entity_id), "%s", er->entity_id);
                snprintf(cm->label, sizeof(cm->label), "%s", er->name[0] ? er->name : "摄像头");
                if (find_state_obj(states_json, er->entity_id, eb, sizeof(eb))) {
                    s1e_json_get_string(eb, "state", cm->state, sizeof(cm->state));
                }
            }
            if (st->camera_idx >= st->camera_count) st->camera_idx = 0;
        } else if (r->kind == PG_SCENES) {
            st->scene_count = 0;
            for (int j = 0; j < r->ent_count && st->scene_count < RSD_MAX_SCENES; j++) {
                const rsd_ent_ref *er = &r->ents[j];
                rsd_ha_tile *sc = &st->scenes[st->scene_count++];
                memset(sc, 0, sizeof(*sc));
                snprintf(sc->entity_id, sizeof(sc->entity_id), "%s", er->entity_id);
                const char *dot = strchr(er->entity_id, '.');
                size_t dl = dot ? (size_t)(dot - er->entity_id) : 5;
                if (dl >= sizeof(sc->domain)) dl = sizeof(sc->domain) - 1;
                memcpy(sc->domain, er->entity_id, dl);
                sc->domain[dl] = '\0';
                snprintf(sc->label, sizeof(sc->label), "%s", er->name[0] ? er->name : "场景");
            }
        }
    }
}

static int has_entities_for_kind(int kind, const rsd_state *st)
{
    switch (kind) {
    case PG_DASHBOARD:  return 1;
    case PG_ENERGY:     return st->energy.valid;
    case PG_LIGHTS:     return st->light_count > 0;
    case PG_COVERS:     return st->cover_count > 0;
    case PG_CLIMATE:    return st->climate_count > 0;
    case PG_FLOOR_HEAT: return st->floor_heat_count > 0;
    case PG_HUMIDIFIER: return st->hum_count > 0;
    case PG_PURIFIER:   return st->fan_count > 0;
    case PG_VACUUM:     return st->vacuum_count > 0;
    case PG_SCENES:     return st->scene_count > 0;
    case PG_MEDIA:      return st->has_media;
    case PG_CAMERA:     return st->camera_count > 0;
    default:            return 0;
    }
}

int rsd_pages_build_active(const rsd_pages_cfg *cfg, const rsd_state *st,
                           int *out_kinds, int max_out)
{
    int cnt = 0;
    for (int i = 0; i < cfg->rule_count && cnt < max_out; i++) {
        const rsd_page_rule *r = &cfg->rules[i];
        if (r->mode == PMODE_HIDE) continue;
        if (r->mode == PMODE_AUTO && !has_entities_for_kind(r->kind, st)) continue;
        out_kinds[cnt++] = r->kind;
    }
    if (cnt == 0 && max_out > 0) {
        out_kinds[cnt++] = PG_DASHBOARD;
    }
    return cnt;
}
