"""Record synthetic scheduling calls exercised by the reference unittest suite."""
from __future__ import annotations
from collections.abc import Mapping
from datetime import date, datetime, timedelta
import inspect
import json
from pathlib import Path
import sys
import unittest

reference=Path(sys.argv[1]).resolve()
sys.path.insert(0,str(reference))
import construction_manager.scheduling.engine as engine
import construction_manager.scheduling.critical_path as critical_module
import construction_manager.scheduling.crew_assignment as crew_module

original=engine.calculate_schedule_details
signature=inspect.signature(original)
records=[]
depth=0

def encode(value):
    if isinstance(value,Mapping): return {str(k):encode(v) for k,v in value.items()}
    if isinstance(value,(list,tuple,set)): return [encode(v) for v in value]
    if isinstance(value,(date,datetime)): return value.isoformat()
    if isinstance(value,timedelta): return value.total_seconds()
    return value

def capture(*args,**kwargs):
    global depth
    outer=depth==0
    if outer:
        bound=signature.bind(*args,**kwargs); bound.apply_defaults()
        values=bound.arguments
        calendar=values['calendar']
        name='unknown'
        for frame in inspect.stack():
            test=frame.frame.f_locals.get('self')
            if isinstance(test,unittest.TestCase): name=test.id();break
        record={'name':name,'tasks':encode(values['tasks']),'dependencies':encode(values['dependencies']),
                'project_start':values['project_start'],'available_resources':encode(values['available_resources']),
                'options':{k:encode(values[k]) for k in ('optimization_goal','status_date','crew_max_daily_hours','crew_max_consecutive_days','resource_leveling_mode')}}
        if calendar:
            record['calendar']={'exceptions':encode(calendar.exceptions),'weekend_working':calendar.weekend_working,
                'ignore_noise_restrictions':calendar.ignore_noise_restrictions,
                'sessions':[[a.isoformat(),b.isoformat()] for a,b in calendar.SESSIONS]}
        else: record['calendar']=None
        assignments=values['crew_assignments_out']
        if assignments is None: assignments={}
        bound.arguments['crew_assignments_out']=assignments
        args,kwargs=bound.args,bound.kwargs
    depth+=1
    try:
        dates,reasons=original(*args,**kwargs)
        if outer: record['expected']={'dates':encode(dates),'reasons':encode(reasons),'crew_assignments':encode(assignments)}
        return dates,reasons
    except Exception as error:
        if outer: record['error']=str(error)
        raise
    finally:
        depth-=1
        if outer: records.append(record)

engine.calculate_schedule_details=capture
original_critical=critical_module.critical_path
critical_signature=inspect.signature(original_critical)
def capture_critical(*args,**kwargs):
    bound=critical_signature.bind(*args,**kwargs);bound.apply_defaults();v=bound.arguments
    calendar=v['calendar']
    record={'kind':'critical','name':'critical_path','tasks':encode(v['tasks']),'dependencies':encode(v['dependencies']),
        'crew_max_daily_hours':v['crew_max_daily_hours'],'calendar':None}
    for frame in inspect.stack():
        test=frame.frame.f_locals.get('self')
        if isinstance(test,unittest.TestCase):record['name']=test.id();break
    if calendar:
        record['calendar']={'exceptions':encode(calendar.exceptions),'weekend_working':calendar.weekend_working,
            'ignore_noise_restrictions':calendar.ignore_noise_restrictions,'sessions':[[a.isoformat(),b.isoformat()] for a,b in calendar.SESSIONS]}
    driving=v['driving_relations_out']
    if driving is None:driving=set()
    bound.arguments['driving_relations_out']=driving
    try:
        ids,links=original_critical(*bound.args,**bound.kwargs)
        record['expected']={'task_ids':sorted(ids),'process_links':sorted(links),'driving_links':sorted(driving)}
        return ids,links
    except Exception as error:
        record['error']=str(error);raise
    finally:records.append(record)
critical_module.critical_path=capture_critical
original_crew=crew_module.crew_actual_work_intervals
crew_signature=inspect.signature(original_crew)
def capture_crew(*args,**kwargs):
    bound=crew_signature.bind(*args,**kwargs);bound.apply_defaults();v=bound.arguments;c=v['calendar']
    record={'kind':'crew','name':'crew_actual_work_intervals','tasks':encode(v['tasks']),'dependencies':[],
        'crew':encode(v['crew']),'max_consecutive_days':v['max_consecutive_days'],
        'calendar':{'exceptions':encode(c.exceptions),'weekend_working':c.weekend_working,
            'ignore_noise_restrictions':c.ignore_noise_restrictions,'sessions':[[a.isoformat(),b.isoformat()] for a,b in c.SESSIONS]}}
    for frame in inspect.stack():
        test=frame.frame.f_locals.get('self')
        if isinstance(test,unittest.TestCase):record['name']=test.id();break
    try:
        result=original_crew(*bound.args,**bound.kwargs);record['expected']=encode(result);return result
    except Exception as error:
        record['error']=str(error);raise
    finally:records.append(record)
crew_module.crew_actual_work_intervals=capture_crew
suite=unittest.defaultTestLoader.discover(str(reference/'tests'))
result=unittest.TextTestRunner(verbosity=1).run(suite)
destination=Path(__file__).resolve().parents[1]/'tests/fixtures/scheduler.json'
destination.write_text(json.dumps(records,ensure_ascii=False,indent=2),encoding='utf-8')
print(f'Captured {len(records)} scheduling scenarios')
if not result.wasSuccessful(): sys.exit(1)
