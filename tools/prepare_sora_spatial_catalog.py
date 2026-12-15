"""UTF-8：基于已核目录/技能映射生成可回退的二维空间编排，不改原图和声音。"""
from __future__ import annotations
import argparse
import copy
import hashlib
import json
from collections import Counter
from pathlib import Path


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def migrate(catalog: dict, spells: list[dict]) -> tuple[dict, dict]:
    if catalog['schema'] != 2:
        raise ValueError('源目录必须是尚未迁移的 schema 2')
    data = copy.deepcopy(catalog)
    data['schema'] = 3
    spell_map = {item['tech']: item for item in spells}
    if set(spell_map) != {item['tech'] for item in data['recipes']}:
        raise ValueError('技能映射与目录身份不一致')
    tracks = data['tracks']
    report = {'schema': 3, 'adaptation': '客户端二维空间编排；非原作模型/帧率复原',
              'recipes': [], 'samples': [], 'known_gaps': [
                  '原 X3 模型及通用透明序列烘焙未核准，不生成伪造模型帧',
                  '风之枪 monster/ms10012.eff、MG077_1._EF 节点10 m_zin2_1.bmp 仍沿已有替代节点',
                  '全部样板仍待用户实机观感、遮挡和时序验证']}
    for track in tracks:
        track.update(scope='target', layer='front', follow=True, grounded=True, fit_area=False)
    for recipe in data['recipes']:
        spell = spell_map[recipe['tech']]
        shape = spell['shape']
        projectile = any(tracks[index]['anchor'] == 'projectile' for index in recipe['tracks'])
        recipe['presentation'] = 'global' if shape == 'all' else 'area' if shape in ('circle','line') else 'projectile' if projectile else 'target'
        changed = []
        # 区域主体按一次行动复制；辅助/回复保持每个真实受益者，直线不猜束方向。
        if shape in ('circle','all') and not spell['friendly']:
            body = [index for index in recipe['tracks'] if tracks[index]['anchor'] != 'projectile']
            if body:
                local_source = min(body, key=lambda index: (tracks[index]['width']*tracks[index]['height'],index))
                local = copy.deepcopy(tracks[local_source])
                local.update(anchor='target',scope='target',layer='front',follow=True,grounded=False,
                             fit_area=False,at=0,duration=400,fade=[30,160],scale=[0.65,1.0],
                             width=min(local['width'],42),height=min(local['height'],42),
                             **{'from':[0,-12],'to':[0,-18],'rotate':[0,0]})
                local_index = len(tracks)
                tracks.append(local)
                recipe['tracks'].append(local_index)
                for index in body:
                    tracks[index].update(anchor='area',scope='action' if shape == 'all' else 'area',
                                         follow=False,grounded=True,fit_area=True)
                changed = body
                report['recipes'].append({'tech':recipe['tech'],'name':spell['name'],'shape':shape,
                    'presentation':recipe['presentation'],'body_once':changed,'local_hit':local_index,
                    'local_source_track':local_source,'method':'同法术主体一次＋原轨迹派生局部命中'})
            else:
                report['recipes'].append({'tech':recipe['tech'],'name':spell['name'],'shape':shape,
                    'presentation':recipe['presentation'],'method':'逐受体弹道'})
        else:
            report['recipes'].append({'tech':recipe['tech'],'name':spell['name'],'shape':shape,
                'presentation':recipe['presentation'],'method':'保持真实受体编排'})
    # 已观察完整原贴图：左上为完整大岩，旧主轨使用相邻细长碎片。仍标二维适配。
    stone = copy.deepcopy(data['sprites'][1])
    if stone['file'] != 'mgeart06.png' or stone['rect'] != [128,0,192,128]:
        raise ValueError('石之锤素材前提不匹配')
    stone.update(rect=[0,0,128,128],canvas=[128,128],trim=[0,0],pivot=[64,128])
    rock_index = len(data['sprites'])
    data['sprites'].append(stone)
    rock = tracks[1]
    rock.update(sprite=rock_index,grounded=True,**{'from':[10,0],'to':[0,0],'rotate':[-12,4]})
    rock['height_curve'] = [{'at':0,'height':170},{'at':0.65,'height':100},
                            {'at':420/460,'height':0},{'at':1,'height':0}]
    tracks[0].update(layer='ground',grounded=True)
    report['samples'].append({'tech':96000,'name':'石之锤','track':1,'sprite':rock_index,
        'method':'同原贴图完整岩石裁片＋脚底pivot＋高度曲线；接触仍为原impact',
        'quality':'分层二维适配，非模型预渲染'})
    # 原环形裁片分成上下半片；画布与pivot一致，禁止分别缩放半幅造成接缝。
    wind_index = 76
    ring = tracks[wind_index]
    sprite = data['sprites'][ring['sprite']]
    if sprite['file'] != 'mgwind01.png' or sprite['rect'] != [192,120,256,192]:
        raise ValueError('风之轮环形素材前提不匹配')
    x0,y0,x1,y1 = sprite['rect']
    mid=(y0+y1)//2
    rear = copy.deepcopy(sprite)
    front = copy.deepcopy(sprite)
    rear.update(rect=[x0,y0,x1,mid],canvas=[x1-x0,y1-y0],trim=[0,0],pivot=[(x1-x0)/2,(y1-y0)/2])
    front.update(rect=[x0,mid,x1,y1],canvas=[x1-x0,y1-y0],trim=[0,mid-y0],pivot=[(x1-x0)/2,(y1-y0)/2])
    rear_sprite=len(data['sprites']); data['sprites'].extend([rear,front])
    ring.update(sprite=rear_sprite,layer='behind',grounded=False,**{'rotate':[0,0]})
    front_track=copy.deepcopy(ring)
    front_track.update(sprite=rear_sprite+1,layer='front')
    front_index=len(tracks); tracks.append(front_track)
    next(item for item in data['recipes'] if item['tech']==96006)['tracks'].append(front_index)
    report['samples'].append({'tech':96006,'name':'风之轮','tracks':[wind_index,front_index],
        'method':'原环裁片上下分层、共同画布与pivot、固定俯角不绕屏幕旋转',
        'quality':'分层二维适配'})
    for tech in (96002,96024,96012):
        info=next(row for row in report['recipes'] if row['tech']==tech)
        report['samples'].append({**info,'quality':'原贴图空间编排，待实机'})
    report['totals']={'recipes':len(data['recipes']),'sprites':len(data['sprites']),
                      'tracks':len(tracks),'sounds':len(data['sounds']),
                      'presentations':dict(Counter(item['presentation'] for item in data['recipes']))}
    if data['sounds'] != catalog['sounds'] or any(a['sounds']!=b['sounds'] for a,b in zip(data['recipes'],catalog['recipes'])):
        raise ValueError('迁移不得改音效身份和时点')
    return data,report


def main() -> None:
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--catalog',type=Path,required=True)
    parser.add_argument('--spells',type=Path,required=True)
    parser.add_argument('--output',type=Path,default=Path(__file__).resolve().parents[1]/'resources/effects/arcane-sora/catalog-spatial-v3.json')
    parser.add_argument('--report',type=Path,required=True)
    args=parser.parse_args()
    if args.catalog.resolve()==args.output.resolve() or args.output.name=='catalog.json':
        raise ValueError('必须保留独立的迁移前目录')
    data,report=migrate(json.loads(args.catalog.read_text(encoding='utf-8')),
                        json.loads(args.spells.read_text(encoding='utf-8')))
    report['source_catalog_sha256']=sha(args.catalog)
    report['source_spell_map_sha256']=sha(args.spells)
    args.output.write_text(json.dumps(data,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    report['output_catalog_sha256']=sha(args.output)
    report['output_catalog']=str(args.output)
    legacy=args.output.parent/'catalog.json'
    report['legacy_catalog_unchanged']=legacy.is_file() and sha(legacy)==sha(args.catalog)
    args.report.write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(report['totals'],ensure_ascii=False))


if __name__=='__main__':
    main()