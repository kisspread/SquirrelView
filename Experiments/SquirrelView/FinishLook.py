"""The calibrated native materials. Run after the base material builders."""
from pathlib import Path
import sys
import unreal as u
base=Path(__file__).resolve().parent
sys.path[:0]=[str(base/'Forest'),str(base/'Animal')]
import build_materials as m
import build_fur
levels={
    'Hollow':(.73,1.20), 'Bedding':(.72,1.70), 'Strand':(.86,None),
    'Nut':(.75,None), 'Cup':(.73,None), 'Moss':(.91,None), 'BarkHero':(.98,None)
}

def apply():
    images={k:m.texture(k,False) for k in ('Detail_M','Fibre_N')}
    m.master('Fibre',images)
    for label,(gain,relief) in levels.items():
        mi=u.EditorAssetLibrary.load_asset(m.DEST+'/MI_'+label)
        assert mi
        values={'Gain':gain}
        if relief is not None: values['ReliefScale']=relief
        for key,value in values.items():
            m.EDIT.set_material_instance_scalar_parameter_value(mi,key,value)
            assert abs(m.EDIT.get_material_instance_scalar_parameter_value(mi,key)-value)<.0001
        m.EDIT.update_material_instance(mi)
        m.save(mi)
    build_fur.build(False)
    build_fur.build(True)
    u.log('SQUIRREL_FINISH_READY')

if __name__=='__main__':apply()
