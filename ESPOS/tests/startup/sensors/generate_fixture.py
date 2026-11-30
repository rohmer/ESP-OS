from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/"tools/python"))
import espos_config
output=Path(sys.argv[1])
document={"espos":{"name":"startup-sensor-contract","profile":"full"},"wifi":{"enabled":False},
 "i2c":[{"id":"sensorbus","sda":8,"scl":9,"frequency":100000,"pullups":True}],
 "drivers":[{"platform":"bme680","id":"first","i2c_id":"sensorbus"},{"platform":"sht4x","id":"second","i2c_id":"sensorbus"}]}
if sys.argv[2]=="empty":document["i2c"]=[];document["drivers"]=[]
output.write_bytes(espos_config.cpp_source(espos_config.validate(document)).encode())
