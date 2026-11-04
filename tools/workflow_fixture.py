"""Generate a full synthetic workflow storage snapshot from the Python reference."""
from __future__ import annotations
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import sys
import tempfile
sys.path.insert(0,sys.argv[1])
from construction_manager.database import Database

with tempfile.TemporaryDirectory() as temporary:
    path=Path(temporary)/'workflow.db'
    db=Database(path)
    db.update_settings('对照计划','2026-09-07',work_sessions='06:00-10:00,14:00-18:00',overtime_holiday=True)
    db.save_calendar_exception('2026-09-08',False,'节日')
    db.add_trade('抹灰工','#aabbcc')
    db.add_resource('施工班','crew',skills=['抹灰工'])
    first=db.add_process_template('地坪作业','抹灰工')
    event=db.add_work_template_step(first,'材料到场','milestone','prerequisite',duration_minutes=0,event_status='pending')
    work=db.add_work_template_step(first,'施工',default_trade='抹灰工',duration_minutes=360)
    wait=db.add_work_template_step(first,'养护','wait','postcondition',duration_minutes=120,calendar_type='elapsed')
    rule=db.add_work_template_step_dependency(first,event,work,lag_days=1)
    db.add_work_template_step_dependency(first,work,wait,'SS',0,'workday')
    second=db.add_process_template('验收作业')
    db.add_work_template_step(second,'验收','inspection',duration_minutes=30)
    root=db.create_work_template_instance(first,'一层地坪')
    db.create_work_template_instance(second,'一层验收')
    db.add_process_template_dependency(first,second,'FS',2)
    db.sync_process_template_dependencies();db.sync_work_template_dependencies()
    db.delete_work_template_step_dependency(rule)
    db.add_work_template_step_dependency(first,event,work,'SS',2,'workday')
    db.sync_work_template_dependencies()
    children={t['work_template_step_id']:t['id'] for t in db.direct_children(root)}
    for relation in db.dependencies():
        if relation['predecessor_id']==children[event]:db.delete_dependency(relation['id'])
    db.add_dependency(children[event],children[work],'FF')
    db.sync_work_template_dependencies()
    a=db.add_path_node('卸货区','loading');b=db.add_path_node('货梯口','elevator');c=db.add_path_node('房间A','workface')
    one=db.add_path_segment('卸货区至货梯',a,b,travel_minutes=15)
    two=db.add_path_segment('货梯至房间A',b,c,travel_minutes=10)
    db.save_path_segment_calendar_exception(one,'2026-09-09',False,'封路')
    route=db.add_route_template('运输路线','抹灰工');db.add_route_template_step(route,one);db.add_route_template_step(route,two)
    db.create_route_instance(route,'材料运输')
    db.update_trade('抹灰工','粉刷工','#112233')
    snapshot={}
    with closing(sqlite3.connect(path)) as connection:
        connection.row_factory=sqlite3.Row
        for table in connection.execute("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name").fetchall():
            name=table['name']
            columns={r['name']:{'type':r['type'],'notnull':r['notnull'],'default':r['dflt_value'],'pk':r['pk']} for r in connection.execute(f'PRAGMA table_info({name})')}
            rows=[{k:v for k,v in dict(r).items() if k not in ('created_at','updated_at')} for r in connection.execute(f'SELECT * FROM {name}')]
            snapshot[name]={'columns':columns,'rows':rows}
    destination=Path(__file__).resolve().parents[1]/'tests/fixtures/database/workflow.json'
    destination.write_text(json.dumps(snapshot,ensure_ascii=False,indent=2),encoding='utf-8')
    print('Generated workflow storage snapshot')
